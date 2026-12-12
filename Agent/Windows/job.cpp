#include "agent.h"
#include "editing/DocumentGeometry.h"
#include <QFontMetricsF>
#include <QPainter>
#include <QUuid>
namespace agent {
Layer &Job::findLayer(string s) {
    Layer *result = nullptr;
    for (auto &l : d.layers)
        if (l.name == s || qs(s).compare(qs(l.id), Qt::CaseInsensitive) == 0) {
            check(!result, "Ambiguous layer " + s);
            result = &l;
        }
    check(result, "Unknown layer " + s);
    return *result;
}
void Job::add(Layer l) {
    l.id = newId();
    active = l.id;
    l.transform.width = l.raster ? l.raster->width : d.width;
    l.transform.height = l.raster ? l.raster->height : d.height;
    d.layers.push_back(move(l));
}
void Job::options(Fields &f, Layer &l) {
    l.name = f.text("name", l.name);
    check(!qs(l.name).trimmed().isEmpty(), "Empty layer name");
    if (f.has("effects")) {
        check(bool(l.raster), "Effects require pixels");
        l.effects = styles(Fields(f.take("effects")), false);
        if (l.effects.active())
            warnings.push_back("Native style preview approximates effects. Shadow and glow sampling radii "
                               "cap at 12 pixels.");
    }
    l.opacity = f.num("opacity", l.opacity, 0, 1);
    l.visible = f.flag("visible", l.visible);
    if (f.has("parent")) {
        auto p = f.text("parent");
        l.parentId = p.empty() ? "" : findLayer(p).id;
    }
    if (f.has("clipTo")) {
        auto p = f.text("clipTo");
        if (!p.empty())
            check(bool(findLayer(p).raster), "clipTo needs pixels");
        l.maskSourceId = p.empty() ? "" : findLayer(p).id;
    }
    if (f.has("mask")) {
        Fields m(f.take("mask"));
        if (m.data.contains("kind") && m.data.at("kind") == "clear") {
            m.take("kind");
            m.finish();
            l.mask.reset();
        } else
            l.mask = Mask{selection(m, l)};
    }
    if (f.has("maskEnabled")) {
        check(bool(l.mask), "No mask to toggle");
        l.mask->enabled = f.flag("maskEnabled");
    }
    if (l.raster) {
        auto &t = l.transform;
        t.x = f.num("x", t.x);
        t.y = f.num("y", t.y);
        t.width = f.num("w", t.width, 1, 300000);
        t.height = f.num("h", t.height, 1, 300000);
        t.rotation = f.num("rotation", t.rotation);
        t.flipX = f.flag("flipX", t.flipX);
        t.flipY = f.flag("flipY", t.flipY);
        if (f.has("blend")) {
            auto name = f.text("blend");
            if (name == "Linear Dodge (Add)")
                name = "Linear Dodge";
            auto it = find(blendNames.begin(), blendNames.end(), name);
            check(it != blendNames.end(), "Unsupported blend");
            l.blend = Blend(it - blendNames.begin());
        }
    }
}
void Job::apply(Fields &f) {
    string op = f.text("op");
    static const set<string> rasterOps = {
        "heal",          "distort",  "brush",           "erase",     "clone",    "spot",
        "smudge",        "liquify",  "gradientFill",    "blurBrush", "lens",     "bloom",
        "tonalContrast", "vignette", "progressiveBlur", "dither",    "scanlines"};
    if (rasterOps.contains(op))
        return retouch(op, f);
    Layer l;
    l.name = op;
    if (op == "move" || op == "duplicate" || op == "merge" || op == "wrap" || op == "ungroup" ||
        op == "copyMask" || op == "toggleMaskLink")
        return command(op, f);
    if (op == "trim")
        return trim(f);
    if (op == "replace") {
        auto &target = findLayer(f.text("target"));
        check(!target.adjustmentJson.empty(), "replace requires an adjustment");
        target.adjustmentJson = adjustment(f.text("kind"), f);
        options(f, target);
        return;
    }
    if (op == "crop" || op == "resize") {
        int w = f.dim("width"), h = f.dim("height");
        surface(w, h);
        if (op == "move" || op == "duplicate" || op == "merge" || op == "wrap" || op == "ungroup" ||
            op == "copyMask" || op == "toggleMaskLink")
            return command(op, f);
        if (op == "trim")
            return trim(f);
        if (op == "replace") {
            auto &target = findLayer(f.text("target"));
            check(!target.adjustmentJson.empty(), "replace requires an adjustment");
            target.adjustmentJson = adjustment(f.text("kind"), f);
            options(f, target);
            return;
        }
        if (op == "crop")
            d = editing::cropDocument(d, {f.num("x", 0), f.num("y", 0), double(w), double(h)});
        else {
            d = editing::imageResize(d, {w, h, d.resolution});
            for (auto &a : d.layers) {
                a.text.reset();
                a.shapeJson.clear();
            }
            warnings.push_back("Resize rasterizes text and shapes.");
        }
        return;
    }
    if (op == "turn") {
        d = editing::rotateCanvas(d, f.flag("clockwise", true));
        return;
    }
    if (op == "flip") {
        d = editing::flipCanvas(d, f.flag("horizontal", true));
        return;
    }
    if (op == "set" || op == "select" || op == "remove") {
        auto &a = findLayer(f.text("target"));
        if (op == "remove") {
            auto id = a.id;
            d.layers.erase(d.layers.begin() + (&a - d.layers.data()));
            if (active == id)
                active = d.layers.empty() ? "" : d.layers.back().id;
        } else if (op == "select")
            active = a.id;
        else
            options(f, a);
        return;
    }
    if (op == "group") {
        l.group = true;
        l.name = f.text("name");
    } else if (op == "place") {
        auto path = qs(f.text("path"));
        J metadata;
        l = isRaw(path) ? develop(path, Fields(J::object()), 0, metadata) : decode(path);
        l.name = QFileInfo(path).fileName().toStdString();
    } else if (op == "shape") {
        int w = f.dim("width", d.width), h = f.dim("height", d.height);
        surface(w, h);
        auto c = f.color("color");
        l.name = f.text("kind", "Rectangle");
        double r = f.num("radius", 0, 0, 30000);
        auto style = rgb(c);
        style["kind"] = l.name;
        style["cornerRadius"] = r;
        QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        QRectF box(0, 0, w, h);
        if (l.name == "Rectangle") {
            p.drawRoundedRect(box, r, r);
        } else if (l.name == "Ellipse") {
            check(!r, "Radius only for rectangles");
            p.drawEllipse(box);
        } else if (l.name == "Line") {
            check(!r, "Radius only for rectangles");
            double lw = f.num("lineWidth", 1, 1, 2000);
            style["lineWidth"] = lw;
            style["start"] = {0, 0};
            style["end"] = {1, 1};
            p.setPen(QPen(c, lw, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(box.topLeft(), box.bottomRight());
        } else
            throw runtime_error("Unknown shape kind");
        p.end();
        l.shapeJson = style.dump();
        l.raster = raster(image);
    } else if (op == "text") {
        auto content = qs(f.text("content"));
        check(content.size() <= 100000 && !content.isEmpty(), "Invalid text");
        auto name = qs(f.text("font", "Helvetica"));
        QFont font(name);
        if (name == "Helvetica" || name == "Helvetica-Bold") {
            font.setFamily("Arial");
            font.setBold(name.endsWith("Bold"));
        }
        font.setPixelSize(int(lround(f.num("size", 48, 1, 2000))));
        font.setLetterSpacing(QFont::AbsoluteSpacing, f.num("tracking", 0, -100, 1000));
        int align = f.choice("align", {"Left", "Center", "Right"});
        int flags = Qt::AlignTop | (align == 0   ? Qt::AlignLeft
                                    : align == 1 ? Qt::AlignHCenter
                                                 : Qt::AlignRight);
        auto size = QFontMetrics(font).size(flags, content);
        int w = size.width() + 24, h = size.height() + 24;
        if (f.has("width")) {
            w = f.dim("width");
            h = f.dim("height");
            flags |= Qt::TextWordWrap;
        }
        surface(w, h);
        QImage img(w, h, QImage::Format_RGBA8888_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setFont(font);
        auto c = f.color("color");
        p.setPen(c);
        TextContent style;
        style.value = content.toStdString();
        style.fontFamily = name.toStdString();
        style.fontSize = font.pixelSize();
        style.red = c.redF();
        style.green = c.greenF();
        style.blue = c.blueF();
        style.tracking = font.letterSpacing();
        style.alignment = TextAlignment(align);
        if (flags & Qt::TextWordWrap) {
            style.boxWidth = w;
            style.boxHeight = h;
        }
        l.text = style;
        p.drawText(img.rect().adjusted(12, 12, -12, -12), flags, content);
        p.end();
        l.name = "Text";
        l.raster = raster(img);
    } else if (op == "stamp" || op == "camera") {
        l.raster = render();
        if (op == "camera") {
            auto settings = camera(f, l.raster);
            filters::CameraRawView view;
            view.scopeLimit = -1;
            if (f.flag("deep")) {
                l.deep = filters::renderCameraRaw(*deep(), settings, view, nullptr);
                l.raster = rasterFromDeep(*l.deep);
            } else if (auto result = filters::renderCameraRaw(*l.raster, settings, view, nullptr).raster)
                l.raster = result;
        }
        warnings.push_back(op + " creates a " + (l.deep ? "16" : "8") + "-bit composite layer.");
    } else if (op == "autoLevels") {
        l.adjustmentJson = autoLevels(render(), f);
        l.name = "Auto Levels";
    } else {
        l.adjustmentJson = adjustment(op, f);
        l.name = str(parse(l.adjustmentJson).at("kind"));
    }
    add(move(l));
    options(f, d.layers.back());
}
J Job::describe() const {
    J layers = J::array();
    for (auto &l : d.layers) {
        auto t = l.transform;
        string kind = l.text                     ? "text"
                      : !l.shapeJson.empty()     ? "shape"
                      : l.group                  ? "group"
                      : l.adjustmentJson.empty() ? "pixels"
                                                 : str(parse(l.adjustmentJson).at("kind"));
        J row = {{"id", l.id},
                 {"name", l.name},
                 {"kind", kind},
                 {"visible", l.visible},
                 {"opacity", l.opacity},
                 {"blend", l.blend == Blend::LinearDodge ? "Linear Dodge (Add)" : blendNames[int(l.blend)]},
                 {"bounds", {t.x, t.y, t.width, t.height}},
                 {"rotation", t.rotation},
                 {"flipX", t.flipX},
                 {"flipY", t.flipY},
                 {"mask", l.mask ? (l.mask->enabled ? "enabled" : "disabled") : "none"}};
        if (!l.parentId.empty())
            row["parent"] = l.parentId;
        if (!l.maskSourceId.empty())
            row["clipTo"] = l.maskSourceId;
        if (l.raster) {
            row["pixels"] = {l.raster->width, l.raster->height};
            row["bits"] = l.deep ? 16 : 8;
        }
        layers.push_back(row);
    }
    J out = {{"ok", true},
             {"engine", "Compositor Agent C++ (CPU)"},
             {"agentVersion", "2.0"},
             {"projectFormat", 14},
             {"width", d.width},
             {"height", d.height},
             {"resolution", d.resolution},
             {"layers", layers},
             {"warnings", warnings}};
    if (!active.empty())
        out["active"] = active;
    out.update(extra);
    return out;
}
} // namespace agent
