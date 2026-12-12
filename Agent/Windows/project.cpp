#include "agent.h"
#include <QImageReader>
#include <QUuid>
namespace agent {
namespace {
string uuid(string value) {
    QUuid id(qs(value));
    check(!id.isNull() && value.size() == 36, "Invalid project UUID");
    return id.toString(QUuid::WithoutBraces).toUpper().toStdString();
}
QString member(QString root, QString relative) {
    QFileInfo file(QDir(root).filePath(relative));
    auto path = file.canonicalFilePath();
    check(file.isFile() && !file.isSymLink() && QDir(root).relativeFilePath(path) == relative,
          "Missing or unsafe project asset");
    return path;
}
J geometry(Transform t) {
    return {{"origin", {t.x, t.y}},
            {"size", {t.width, t.height}},
            {"rotation", t.rotation},
            {"flipX", t.flipX},
            {"flipY", t.flipY},
            {"sampling", t.sampling == Transform::Sampling::High      ? "High quality"
                         : t.sampling == Transform::Sampling::Nearest ? "Nearest"
                                                                      : "Smooth"}};
}
Transform transform(Fields f) {
    auto p = f.array("origin", 2, 2), s = f.array("size", 2, 2);
    Transform t{number(p[0], "x"),
                number(p[1], "y"),
                number(s[0], "width", 1, 300000),
                number(s[1], "height", 1, 300000),
                f.num("rotation", 0),
                f.flag("flipX"),
                f.flag("flipY")};
    t.sampling = Transform::Sampling(f.choice("sampling", {"Nearest", "Smooth", "High quality"}));
    f.finish();
    return t;
}
void validateShape(Fields f) {
    auto kind = f.text("kind");
    check(kind == "Rectangle" || kind == "Ellipse" || kind == "Line", "Unknown v14 shape");
    for (auto key : {"red", "green", "blue"})
        number(f.take(key), key, 0, 1);
    number(f.take("cornerRadius"), "cornerRadius", 0, 30000);
    check(!f.flag("smoothing"), "Smoothed shape metadata unavailable");
    if (kind == "Line") {
        f.num("lineWidth", 1, .01, 2000);
        for (auto key : {"start", "end"})
            if (f.has(key))
                for (auto &v : f.array(key, 2, 2))
                    number(v, key, 0, 1);
    }
    f.finish();
}
const vector<string> alignments = {"Left", "Center", "Right"};
J textStyle(const TextContent &t) {
    J v = {
        {"content", t.value},     {"fontName", t.fontFamily}, {"fontSize", t.fontSize},
        {"red", t.red},           {"green", t.green},         {"blue", t.blue},
        {"tracking", t.tracking}, {"leading", t.leading},     {"alignment", alignments.at(int(t.alignment))}};
    if (t.boxWidth)
        v["boxSize"] = {*t.boxWidth, *t.boxHeight};
    return v;
}
TextContent readText(Fields f) {
    TextContent t;
    t.value = f.text("content");
    t.fontFamily = f.text("fontName");
    t.fontSize = f.num("fontSize", 48, 1, 2000);
    t.red = f.num("red", 0, 0, 1);
    t.green = f.num("green", 0, 0, 1);
    t.blue = f.num("blue", 0, 0, 1);
    t.tracking = f.num("tracking", 0, -100, 1000);
    t.leading = f.num("leading", 0, 0, 5000);
    t.alignment = TextAlignment(f.choice("alignment", alignments));
    if (f.has("boxSize")) {
        auto size = f.array("boxSize", 2, 2);
        t.boxWidth = number(size[0], "width", 1, 30000);
        t.boxHeight = number(size[1], "height", 1, 30000);
    }
    check(qs(t.value).size() <= 100000, "Text too long");
    f.finish();
    return t;
}
} // namespace
void Job::loadProject(QString path, bool metadata) {
    auto root = QDir(path).canonicalPath();
    check(!root.isEmpty(), "Missing project");
    QFile manifest(member(root, "manifest.json"));
    check(manifest.open(QIODevice::ReadOnly) && manifest.size() <= 4 * 1024 * 1024, "Invalid manifest size");
    Fields m(parse(manifest.readAll().toStdString()));
    check(m.text("format") == "com.compositor.project" &&
              integer(m.take("version"), "version", 14, 14) == 14 && m.text("colorSpace") == "sRGB",
          "Expected sRGB .comp v14");
    d.id = uuid(m.text("documentID"));
    d.width = m.dim("width");
    d.height = m.dim("height");
    surface(d.width, d.height);
    d.resolution = m.num("resolution", 72, 1, 9600);
    if (m.has("activeLayerID"))
        active = uuid(m.text("activeLayerID"));
    for (auto &g : m.array("guides", 1000)) {
        Fields f(g);
        d.guides.push_back(
            {uuid(f.text("id")), f.choice("axis", {"horizontal", "vertical"}) == 0, f.num("position", 0)});
        f.finish();
    }
    uint64_t images = 0, masks = 0;
    for (auto &r : m.array("layers", 10000)) {
        Fields f(r);
        Layer l;
        l.id = uuid(f.text("id"));
        l.name = f.text("name");
        l.visible = f.flag("isVisible", true);
        l.group = f.flag("isGroup");
        l.opacity = f.num("opacity", 1, 0, 1);
        l.transform = transform(Fields(f.take("transform")));
        if (f.has("parentID"))
            l.parentId = uuid(f.text("parentID"));
        if (f.has("maskSourceID"))
            l.maskSourceId = uuid(f.text("maskSourceID"));
        auto blend = f.text("blendMode", "Normal");
        if (blend == "Linear Dodge (Add)")
            blend = "Linear Dodge";
        auto it = find(blendNames.begin(), blendNames.end(), blend);
        check(it != blendNames.end(), "Unknown blend");
        l.blend = Blend(it - blendNames.begin());
        if (f.has("effects")) {
            check(f.has("imageFile"), "Effects require pixels");
            l.effects = styles(Fields(f.take("effects")), true);
            if (l.effects.active())
                warnings.push_back("Native layer effect sampling radii are limited.");
        }
        if (f.has("adjustment"))
            l.adjustmentJson = fromV14(f.take("adjustment"));
        auto asset = [&](bool mask) {
            string name = l.id + (mask ? ".mask.png" : ".png");
            check(f.text(mask ? "maskFile" : "imageFile") == name, "Invalid embedded filename");
            auto file = member(root, qs("images/" + name));
            QFile encoded(file);
            check(encoded.open(QIODevice::ReadOnly) && encoded.size() <= 512LL * 1024 * 1024,
                  "Invalid asset size");
            auto header = encoded.peek(33);
            check(header.size() == 33 && header.startsWith("\x89PNG\r\n\x1a\n") &&
                      (mask ? (header[24] == 8 && header[25] == 0)
                            : (header[24] == 8 || (header[24] == 16 && header[25] == 6))),
                  "Invalid project PNG depth or channels");
            auto size = QImageReader(&encoded, "png").size();
            surface(size.width(), size.height());
            auto &total = mask ? masks : images;
            total += uint64_t(size.width()) * size.height();
            check(total <= 100000000, "Project asset budget exceeded");
            return file;
        };
        if (f.has("imageFile")) {
            check(!l.group && l.adjustmentJson.empty(), "Invalid image layer");
            auto file = asset(false);
            if (!metadata) {
                auto a = decode(file);
                l.raster = a.raster;
                l.deep = a.deep;
            }
            if (f.has("shape")) {
                auto shape = f.take("shape");
                check(shape.is_object() && !f.has("text"), "Invalid shape metadata");
                validateShape(Fields(shape));
                l.shapeJson = shape.dump();
            }
            if (f.has("text"))
                l.text = readText(Fields(f.take("text")));
        }
        if (f.has("maskFile")) {
            auto file = asset(true);
            Mask mask;
            mask.enabled = f.flag("maskEnabled", true);
            mask.linked = f.flag("maskLinked", true);
            if (f.has("maskPlacement"))
                mask.placement = transform(Fields(f.take("maskPlacement")));
            if (!metadata)
                mask.raster = gray(QImage(file));
            else
                mask.raster = make_shared<GrayRaster>(GrayRaster{1, 1, {0}});
            l.mask = mask;
        }
        f.finish();
        d.layers.push_back(move(l));
    }
    m.finish();
    validateDocument(d);
    check(active.empty() || any_of(d.layers.begin(), d.layers.end(), [&](auto &l) { return l.id == active; }),
          "Missing active layer");
}
void Job::saveProject(QString root) const {
    QDir cwd;
    check(cwd.mkdir(root) && cwd.mkdir(root + "/images"), "Cannot create project");
    J m = {{"format", "com.compositor.project"},
           {"version", 14},
           {"colorSpace", "sRGB"},
           {"documentID", d.id},
           {"width", d.width},
           {"height", d.height},
           {"resolution", d.resolution},
           {"layers", J::array()}};
    if (!active.empty())
        m["activeLayerID"] = active;
    for (auto &g : d.guides)
        m["guides"].push_back(
            {{"id", g.id}, {"axis", g.horizontal ? "horizontal" : "vertical"}, {"position", g.position}});
    for (auto &l : d.layers) {
        J r = {
            {"id", l.id},
            {"name", l.name},
            {"isVisible", l.visible},
            {"transform", geometry(l.transform)},
            {"opacity", l.opacity},
            {"blendMode", l.blend == Blend::LinearDodge ? "Linear Dodge (Add)" : blendNames[int(l.blend)]}};
        if (l.effects.specified)
            r["effects"] = styleRecord(l.effects);
        if (l.group)
            r["isGroup"] = true;
        if (!l.parentId.empty())
            r["parentID"] = l.parentId;
        if (!l.maskSourceId.empty())
            r["maskSourceID"] = l.maskSourceId;
        if (!l.adjustmentJson.empty())
            r["adjustment"] = toV14(l.adjustmentJson);
        if (!l.shapeJson.empty())
            r["shape"] = parse(l.shapeJson);
        if (l.text)
            r["text"] = textStyle(*l.text);
        if (l.raster) {
            auto name = l.id + ".png";
            r["imageFile"] = name;
            writeImage(root + "/images/" + qs(name), l.deep ? pixels(l.deep) : pixels(l.raster));
        }
        if (l.mask) {
            auto name = l.id + ".mask.png";
            r["maskFile"] = name;
            r["maskEnabled"] = l.mask->enabled;
            r["maskLinked"] = l.mask->linked;
            if (l.mask->placement)
                r["maskPlacement"] = geometry(*l.mask->placement);
            writeImage(root + "/images/" + qs(name), grayImage(l.mask->raster));
        }
        m["layers"].push_back(r);
    }
    auto bytes = QByteArray::fromStdString(m.dump());
    QFile file(root + "/manifest.json");
    check(bytes.size() <= 4 * 1024 * 1024 && file.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
              file.write(bytes) == bytes.size() && file.flush(),
          "Manifest write failed");
    file.close();
    Job reload;
    reload.loadProject(root, false);
    check(reload.describe().at("layers") == describe().at("layers") && reload.active == active,
          "Project reload mismatch");
}
} // namespace agent
