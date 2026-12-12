#include "agent.h"
#include "editing_transform/Distortion.h"
#include "filters/PixelFilters.h"
#include "retouch/RetouchSession.h"
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>
extern "C" {
#include "DitherPixels.h"
#include "PatchPixels.h"
}
namespace agent {
namespace {
Image screenFilter(string op, Fields &f, Image src) {
    auto colors = f.choice("colors", {"Black & White", "Two Colors", "Original"});
    auto palette = [&](auto &p) {
        p.originalColors = colors == 2;
        auto store = [](QColor c, uint8_t *a) {
            a[0] = uint8_t(c.red());
            a[1] = uint8_t(c.green());
            a[2] = uint8_t(c.blue());
        };
        store(colors == 1 ? f.color("dark", "#000000") : QColor(Qt::black), p.dark);
        store(colors == 1 ? f.color("light") : QColor(Qt::white), p.light);
        p.density = float(f.num("density", 0, -100, 100) / 100);
        p.contrast = float(f.num("contrast", 0, -100, 100) / 100);
    };
    int w = src->width, h = src->height;
    auto percent = [&](string k, double def = 0) { return float(f.num(k, def, 0, 100) / 100); };
    if (op == "scanlines") {
        ScanlinesParams p{};
        palette(p);
        p.spacing = int(lround(f.num("lineSpacing", 4, 2, 32)));
        p.thickness = percent("thickness", 70);
        p.dots = percent("dots");
        p.wobble = float(f.num("wobble", 0, 0, 64));
        p.displace = float(f.num("displace", 0, -100, 100));
        p.threshold = percent("threshold");
        p.split = float(round(f.num("split", 0, 0, 16)));
        p.blackLevel = percent("blackLevel");
        p.smoothness = percent("smoothness", 50);
        auto data = src->rgba();
        check(scanlines_apply(data.data(), w, h, w * 4, &p), "Scanlines allocation failed");
        auto glow = percent("glow");
        if (glow > 0) {
            filters::Settings s;
            s.radius = p.spacing * 3 + 3;
            auto blurred =
                filters::runPixels(filters::Kind::GaussianBlur, *Raster::fromRgba(w, h, data.data(), w * 4),
                                   s, 1, 0, nullptr, {}, {true, true, true, true})
                    ->rgba();
            dither_glow(data.data(), blurred.data(), w, h, w * 4, glow);
        }
        return Raster::fromRgba(w, h, data.data(), w * 4);
    }
    DitherParams p{};
    palette(p);
    p.style = f.choice("style", {"Atkinson (Classic Mac)", "Floyd–Steinberg", "Bayer 2 × 2", "Bayer 4 × 4",
                                 "Bayer 8 × 8", "Halftone Dots", "Halftone Lines", "Halftone Diamonds",
                                 "Mac Patterns", "ASCII"});
    p.cell = int(lround(f.num("cellSize", 8, 4, 64)));
    p.angle = float(f.num("angle", 45, -90, 90) * 3.141592653589793 / 180);
    p.diffusion = percent("diffusion", 100);
    p.lightOnDark = f.flag("lightOnDark", true);
    p.levels = integer(f.take("levels", 2), "levels", 2, 8);
    vector<uint8_t> glyphs;
    vector<float> cover;
    int block = 1;
    if (p.style == DITHER_GLYPHS) {
        p.glyphHeight = int(lround(f.num("textSize", 14, 6, 64)));
        p.glyphWidth = int(ceil(p.glyphHeight * .65));
        auto chars = qs(f.text("characters", " .:-=+*#%@"));
        check(chars.size() > 0 && chars.size() <= 64, "Use 1..64 glyphs");
        vector<pair<float, vector<uint8_t>>> sorted;
        QFont font("Consolas");
        font.setPixelSize(p.glyphHeight);
        for (auto ch : chars) {
            QImage img(p.glyphWidth, p.glyphHeight, QImage::Format_Grayscale8);
            img.fill(0);
            QPainter paint(&img);
            paint.setFont(font);
            paint.setPen(Qt::white);
            paint.drawText(img.rect(), Qt::AlignCenter, QString(ch));
            paint.end();
            auto bytes = gray(img)->pixels;
            float total = 0;
            for (auto a : bytes)
                total += a;
            sorted.emplace_back(total / (255 * bytes.size()), move(bytes));
        }
        stable_sort(sorted.begin(), sorted.end(),
                    [](const auto &a, const auto &b) { return a.first < b.first; });
        for (auto &[level, map] : sorted) {
            cover.push_back(level);
            glyphs.insert(glyphs.end(), map.begin(), map.end());
        }
        p.glyphCount = int(cover.size());
        p.glyphs = glyphs.data();
        p.glyphCoverage = cover.data();
    } else
        block = int(lround(f.num("pixelSize", 2, 1, 32)));
    bool dot = f.choice("pixelShape", {"Square", "Dot"}) == 1;
    auto small = pixels(src).scaled((w + block - 1) / block, (h + block - 1) / block, Qt::IgnoreAspectRatio,
                                    Qt::SmoothTransformation);
    check(dither_apply(small.bits(), small.width(), small.height(), small.bytesPerLine(), &p),
          "Dither failed");
    auto out = small.scaled(small.width() * block, small.height() * block).copy(0, 0, w, h);
    if (dot && block > 1)
        dither_dots(out.bits(), w, h, out.bytesPerLine(), block, p.dark);
    return raster(out);
}
Image gradient(Image src, Point a, Point b, Fields &f, double strength) {
    check(a != b, "Gradient endpoints must differ");
    QPointF first(a.x, a.y), last(b.x, b.y);
    QGradient g = f.choice("shape", {"Linear", "Radial"})
                      ? QGradient(QRadialGradient(first, hypot(a.x - b.x, a.y - b.y)))
                      : QGradient(QLinearGradient(first, last));
    g.setColorAt(0, f.color("color", "#000000"));
    g.setColorAt(1, f.color("endColor"));
    auto img = pixels(src);
    QPainter p(&img);
    p.setOpacity(strength);
    p.fillRect(img.rect(), g);
    p.end();
    return raster(img);
}
Image stroke(string op, Fields &f, Image src, Transform t) {
    int w = src->width, h = src->height;
    vector<Point> path;
    for (auto &v :
         f.array("points", 10000, op == "smudge" || op == "liquify" || op == "gradientFill" ? 2 : 1)) {
        auto p = point(v);
        check(p.x >= 0 && p.y >= 0 && p.x <= w && p.y <= h, "Stroke point outside canvas");
        path.push_back(p);
    }
    double strength = f.num("strength", 1, .01, 1);
    if (op == "gradientFill") {
        check(path.size() == 2, "Expected two gradient points");
        return gradient(src, path.front(), path.back(), f, strength);
    }
    double radius = f.num("diameter", 40, 2, 2000) / 2, hardness = f.num("hardness", .5, 0, 1);
    auto draw = [&](auto &session) {
        session.begin(path.front());
        for (size_t i = 1; i < path.size(); i++)
            session.append(path[i]);
        return session.commit();
    };
    if (op == "brush" || op == "erase") {
        graphics::BrushSessionSettings s;
        s.radius = radius;
        s.hardness = hardness;
        s.opacity = strength;
        s.erase = op == "erase";
        if (!s.erase) {
            auto c = f.color("color", "#000000");
            s.color = {uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue())};
        }
        graphics::BrushSession brush(src, s);
        return draw(brush);
    }
    using namespace retouch;
    Settings s;
    s.radius = radius;
    s.hardness = hardness;
    s.opacity = strength;
    Sources sources;
    sources.currentLayer = src;
    if (op == "clone") {
        auto origin = point(f.take("from"));
        check(origin.x >= 0 && origin.x < w && origin.y >= 0 && origin.y < h, "Clone source outside canvas");
        s.mode = Mode::Clone;
        sources.cloneOffset = Point{round(origin.x - path[0].x), round(origin.y - path[0].y)};
    } else if (op == "spot") {
        s.mode = Mode(int(Mode::HealContentAware) +
                      f.choice("method", {"Content-Aware", "Create Texture", "Proximity Match"}));
        s.healingSeed = seed(f);
    } else if (op == "blurBrush") {
        s.mode = Mode::Blur;
        s.blurRadius = f.num("radius", 5, .1, 250);
    } else {
        s.mode = op == "liquify" ? Mode::Liquify : Mode::Smudge;
        check(any_of(path.begin(), path.end(), [&](auto p) { return p != path[0]; }),
              "Warp stroke too short");
    }
    RetouchSession brush(src, t, w, h, s, sources);
    return draw(brush);
}
Image finishFilter(string op, Fields &f, Image src) {
    using namespace filters;
    Settings s;
    Kind k;
    if (op == "progressiveBlur") {
        k = Kind::ProgressiveBlur;
        s.progressiveStart = point(f.take("start"));
        s.progressiveEnd = point(f.take("end"));
        check(s.progressiveStart != s.progressiveEnd, "Expected distinct blur endpoints");
        s.progressiveFrom = f.num("from", 0, 0, 250);
        s.progressiveTo = f.num("to", 20, 0, 250);
        s.progressiveRadial = f.flag("radial");
        s.progressiveInverted = f.flag("invert");
    } else if (op == "lens") {
        k = Kind::LensCorrection;
        s.distortion = number(f.take("distortion"), "distortion", -100, 100);
    } else if (op == "bloom") {
        k = Kind::Bloom;
        s.bloomGlow = true;
        s.bloomAmount = f.num("amount", 40, 0, 100);
        s.bloomRadius = f.num("radius", 24, 1, 150);
    } else if (op == "vignette") {
        k = Kind::Vignette;
        VignetteLayerSettings v;
        v.amount = f.num("amount", 35, 0, 100);
        v.midpoint = f.num("midpoint", 50, 0, 100);
        v.roundness = f.num("roundness", 100, -100, 100);
        v.feather = f.num("feather", 60, 0, 100);
        v.highlights = f.num("highlights", 25, 0, 100);
        auto c = f.color("color", "#000000");
        v.color = {c.redF(), c.greenF(), c.blueF()};
        v.frameWidth = src->width;
        v.frameHeight = src->height;
        s.vignetteLayer = v;
    } else {
        k = Kind::TonalContrast;
        s.tonalLayer = TonalLayerSettings{f.num("amount", 50, 0, 100), f.num("radius", 16, 1, 100),
                                          f.num("shadows", 40, -100, 100), f.num("midtones", 60, -100, 100),
                                          f.num("highlights", 30, -100, 100)};
    }
    return runPixels(k, *src, s, 1, 0);
}
} // namespace
void Job::retouch(string op, Fields &f) {
    Layer *target = f.has("target") ? &findLayer(f.text("target")) : nullptr;
    int w = d.width, h = d.height;
    Transform placement{0, 0, double(w), double(h)};
    if (target)
        check(proxyBase != target->id, "Use stamp before retouching RAW. Full replay uses 16-bit pixels.");
    if (target)
        check(target->raster && !target->deep && !target->text && target->shapeJson.empty() &&
                  target->transform == placement && target->raster->width == w && target->raster->height == h,
              "Use stamp first: need full-canvas untransformed 8-bit pixels");
    else
        check(op != "erase", "Erase requires target");
    Layer l;
    l.raster = target ? target->raster : render();
    l.name = op;
    if (op == "distort") {
        check(!target || !target->mask, "Cannot distort a masked target");
        auto points = f.array("corners", 4, 4);
        editing_transform::Corners corners;
        for (int i = 0; i < 4; i++)
            corners[i] = point(points[i]);
        auto warp = editing_transform::warpRaster(l.raster, placement, corners);
        l.raster = warp.raster;
        placement = warp.transform;
    } else if (op == "heal") {
        auto mask = selection(Fields(f.take("region")), l, true);
        auto data = l.raster->rgba();
        check(patch_fill(data.data(), w * 4, mask->pixels.data(), w, w, h, seed(f)) == 1,
              "No usable source patches for heal");
        l.raster = Raster::fromRgba(w, h, data.data(), w * 4);
    } else if (op == "lens" || op == "vignette" || op == "tonalContrast" || op == "bloom" ||
               op == "progressiveBlur")
        l.raster = finishFilter(op, f, l.raster);
    else if (op == "dither" || op == "scanlines")
        l.raster = screenFilter(op, f, l.raster);
    else
        l.raster = stroke(op, f, l.raster, placement);
    check(bool(l.raster), "No retouch result");
    if (target) {
        target->raster = l.raster;
        target->transform = placement;
        active = target->id;
    } else {
        add(move(l));
        d.layers.back().transform = placement;
        options(f, d.layers.back());
        warnings.push_back(op + " creates an 8-bit composite layer.");
    }
}
} // namespace agent
