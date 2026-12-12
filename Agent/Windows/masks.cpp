#include "agent.h"
#include <QPainter>
#include <numeric>
extern "C" {
#include "graphics/upstream/WandPixels.h"
}
namespace agent {
Point point(const J &p) {
    check(p.is_array() && p.size() == 2, "Expected coordinate pair");
    return {number(p[0], "x"), number(p[1], "y")};
}
namespace {
// Three bounded box passes approximate Gaussian feathering in linear time.
void soften(vector<uint8_t> &a, int w, int h, double amount) {
    if (amount == 0)
        return;
    int r = max(1, int(lround(amount * .6)));
    vector<uint8_t> tmp(a.size());
    auto pass = [&](int rows, int cols, int stride, int step) {
        for (int y = 0; y < rows; y++) {
            int start = y * stride;
            auto sample = [&](int x) { return a[start + clamp(x, 0, cols - 1) * step]; };
            int sum = 0;
            for (int j = -r; j <= r; j++)
                sum += sample(j);
            for (int x = 0; x < cols; x++) {
                tmp[start + x * step] = uint8_t((sum + r) / (2 * r + 1));
                sum += sample(x + r + 1) - sample(x - r);
            }
        }
        a.swap(tmp);
    };
    for (int i = 0; i < 3; i++) {
        pass(h, w, w, 1);
        pass(w, h, 1, w);
    }
}
vector<array<int, 3>> colors(J list) {
    vector<array<int, 3>> result;
    for (auto &c : list) {
        check(c.is_array() && c.size() == 3, "Expected RGB triplet");
        for (auto &k : c)
            integer(k, "RGB", 0, 255);
        result.push_back({c[0], c[1], c[2]});
    }
    return result;
}
void sky(Fields &m, Image src, GrayRaster &mask) {
    int w = src->width, h = src->height;
    int last = int(ceil(m.num("horizon", .75, .01, 1) * h));
    double tol = m.num("tolerance", 35, 1, 150);
    auto &coverage = mask.pixels;
    vector<int> pending;
    auto visit = [&](int i) {
        if (coverage[i])
            return;
        auto p = src->pixel(i % w, i / w);
        if (p.a > 0 && p.b >= p.r - tol * .25 && p.b >= p.g - tol * .25 &&
            ((p.b > p.r + 10 && p.b > 90 && p.g > p.r - tol) ||
             (min({p.r, p.g, p.b}) > 200 - tol && max({p.r, p.g, p.b}) - min({p.r, p.g, p.b}) <= tol))) {
            coverage[i] = 255;
            pending.push_back(i);
        }
    };
    for (int x = 0; x < w; x++)
        visit(x);
    while (!pending.empty()) {
        int i = pending.back();
        pending.pop_back();
        if (i % w)
            visit(i - 1);
        if (i % w + 1 < w)
            visit(i + 1);
        if (i >= w)
            visit(i - w);
        if (i + w < w * last)
            visit(i + w);
    }
    check(any_of(coverage.begin(), coverage.end(), [](auto a) { return a != 0; }),
          "No top-connected sky candidate");
}
} // namespace
Gray Job::selection(Fields m, Layer &l, bool region) {
    int w = l.raster ? l.raster->width : d.width, h = l.raster ? l.raster->height : d.height;
    auto kind = m.text("kind", "ellipse");
    auto result = make_shared<GrayRaster>();
    result->width = w;
    result->height = h;
    auto &a = result->pixels;
    a.resize(size_t(w) * h);
    int combine = region ? 0 : m.choice("combine", {"replace", "union", "intersect", "subtract"});
    bool invert = !region && m.flag("invert");
    double feather = m.num("feather", 0, 0, 1000);
    if (kind == "ellipse" || kind == "rect" || kind == "polygon") {
        QImage img(w, h, QImage::Format_Grayscale8);
        check(!img.isNull(), "Mask allocation failed");
        img.fill(0);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        if (kind == "polygon") {
            QPolygonF poly;
            for (auto &pair : m.array("points", 10000, 3)) {
                auto v = point(pair);
                poly << QPointF(v.x, v.y);
            }
            p.drawPolygon(poly, Qt::WindingFill);
        } else {
            QRectF box(number(m.take("x"), "x"), number(m.take("y"), "y"),
                       number(m.take("width"), "width", 1, 30000),
                       number(m.take("height"), "height", 1, 30000));
            if (kind == "rect")
                p.drawRect(box);
            else
                p.drawEllipse(box);
        }
        p.end();
        a = gray(img)->pixels;
        check(any_of(a.begin(), a.end(), [](auto v) { return v != 0; }), "Empty region or outside image");
    } else if (!region && kind == "file") {
        auto img = pixels(decode(qs(m.text("path"))).raster);
        a = gray(img.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation))->pixels;
    } else if (!region && (kind == "colorRange" || kind == "wand" || kind == "sky")) {
        check(l.raster || !l.adjustmentJson.empty(), "Selection requires pixels or adjustment");
        Image src = l.raster;
        if (!src) {
            auto copy = d;
            for (auto &item : copy.layers)
                if (item.id == l.id)
                    item.visible = false;
            src = SoftwareRenderer().render(copy, 0, 0, w, h);
        }
        if (kind == "wand") {
            auto at = point(m.take("at"));
            check(at.x >= 0 && at.x < w && at.y >= 0 && at.y < h, "Wand point outside image");
            int tolerance = integer(m.take("tolerance", 32), "tolerance", 0, 255);
            check(wand_mask(src->rgba().data(), w, h, w * 4, size_t(at.x), size_t(at.y), 0, tolerance,
                            m.flag("contiguous", true), a.data()) > 0,
                  "Wand selection failed");
        } else if (kind == "sky") {
            sky(m, src, *result);
            warnings.push_back("Sky estimates top-connected blue or neutral areas. Review the mask.");
        } else {
            auto include = colors(m.array("include", 64, 1)),
                 exclude = colors(m.array("exclude", 64 - include.size()));
            int fuzz = integer(m.take("fuzziness", 40), "fuzziness", 0, 200);
            auto img = pixels(src).convertToFormat(QImage::Format_RGBA8888);
            for (int y = 0; y < h; y++) {
                auto p = img.constScanLine(y);
                for (int x = 0; x < w; x++, p += 4) {
                    auto score = [&](const auto &samples) {
                        int dist = 256;
                        for (auto c : samples)
                            dist = min(dist, max({abs(c[0] - p[0]), abs(c[1] - p[1]), abs(c[2] - p[2])}));
                        return max(0, 255 - 255 * dist / (fuzz + 1));
                    };
                    a[y * w + x] = uint8_t(min(score(include), 255 - score(exclude)) * p[3] / 255);
                }
            }
        }
    } else
        throw runtime_error("Unsupported selection: " + kind);
    m.finish();
    soften(a, w, h, feather);
    if (invert)
        for (auto &v : a)
            v = 255 - v;
    if (combine) {
        check(l.mask && !l.mask->placement && l.mask->raster->width == w && l.mask->raster->height == h,
              "Combine requires an existing matching mask");
        auto &prev = l.mask->raster->pixels;
        for (size_t i = 0; i < a.size(); i++)
            a[i] = combine == 1 ? max(a[i], prev[i])
                                : uint8_t((prev[i] * (combine == 2 ? a[i] : 255 - a[i]) + 127) / 255);
    }
    return result;
}
void Job::extract(J &result, const J &names, bool masks, bool run) {
    set<string> ids;
    int i = 0;
    for (auto &name : names) {
        auto &l = findLayer(str(name));
        check(ids.insert(l.id).second, "Duplicate layer reference");
        auto suffix = QString("-%1.png").arg(i++);
        if (masks) {
            check(bool(l.mask), "Layer has no mask");
            auto a = l.mask->raster;
            auto path = "selection" + suffix;
            double coverage = accumulate(a->pixels.begin(), a->pixels.end(), 0.) / (255. * a->pixels.size());
            result["selections"].push_back({{"layer", name},
                                            {"file", path.toStdString()},
                                            {"coverage", coverage},
                                            {"width", a->width},
                                            {"height", a->height}});
            if (run)
                writeImage(path, grayImage(a));
        } else {
            check(bool(l.raster), "Expected a pixel source");
            if (run) {
                writeImage("source" + suffix, l.deep ? pixels(l.deep) : pixels(l.raster));
                if (l.mask)
                    writeImage("mask" + suffix, grayImage(l.mask->raster));
            }
        }
    }
}
} // namespace agent
