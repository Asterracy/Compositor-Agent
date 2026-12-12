#include "agent.h"
#include <QGuiApplication>
#include <QImageReader>
#include <iostream>
namespace agent {
J parse(const string &raw) {
    vector<set<string>> keys;
    check(raw.find('\0') == string::npos, "Embedded NUL");
    return J::parse(raw, [&](int depth, J::parse_event_t event, J &value) {
        check(depth <= 64, "JSON nesting limit exceeded");
        if (event == J::parse_event_t::object_start)
            keys.emplace_back();
        if (event == J::parse_event_t::key)
            check(keys.back().insert(str(value)).second, "Duplicate key " + str(value));
        if (event == J::parse_event_t::object_end)
            keys.pop_back();
        return true;
    });
}
J execute(Fields f, int &step) {
    string mode = f.text("_mode", "inspect");
    bool run = mode == "run";
    check(run || mode == "inspect" || mode == "validate", "Unknown mode");
    if (run) {
        QDir dir;
        check(dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot).empty(),
              "Use an empty staging directory");
        do {
            check(!dir.dirName().endsWith(".comp", Qt::CaseInsensitive), "Cannot write in a .comp package");
        } while (dir.cdUp());
    }
    auto steps = f.array("steps", 256), regions = f.array("regions", 32);
    int side = f.dim("preview", 1200, 4096), quality = int(lround(f.num("quality", .94, 0, 1) * 100));
    bool before = f.flag("before"), assess = f.flag("assess", before);
    auto formats = f.take("exports", J::array({"png"}));
    check(formats.is_array(), "Expected exports array");
    set<string> seen;
    for (auto &v : formats) {
        string fmt = str(v);
        check((fmt == "png" || fmt == "jpg" || fmt == "png16") && seen.insert(fmt).second,
              "Unsupported or duplicate export: " + fmt);
    }
    Job job;
    auto &d = job.d;
    int limit = f.has("_proxy") ? integer(f.take("_proxy"), "_proxy", 256, 4096) : 0;
    if (limit)
        check(formats.empty() && f.has("input"), "Use RAW input and no exports for proxy");
    if (f.has("input")) {
        auto path = qs(f.text("input"));
        bool raw = isRaw(path);
        check(raw || !limit, "Proxy requires RAW");
        auto base = raw ? develop(path, Fields(f.take("raw", J::object())), limit, job.extra) : decode(path);
        if (limit)
            job.warnings.push_back(job.extra.at("proxy").at("decode") == "full"
                                       ? "Full decode fallback. Replay the saved recipe for final output."
                                       : "Half-size draft only. Replay the saved recipe for final output.");
        base.name = "Base";
        d.width = base.raster->width;
        d.height = base.raster->height;
        job.add(move(base));
    } else {
        Fields canvas(f.take("canvas"));
        d.width = canvas.dim("width");
        d.height = canvas.dim("height");
        canvas.finish();
    }
    f.finish();
    surface(d.width, d.height);
    validateDocument(d);
    if (run && (before || assess)) {
        auto img = thumb(pixels(job.render()), side);
        job.extra["before"] = stats(img);
        if (before)
            writeImage("before.png", img);
    }
    for (auto &row : steps) {
        step++;
        Fields args(row);
        job.scale(args);
        job.apply(args);
        args.finish();
        validateDocument(d);
    }
    step = -1;
    auto result = job.describe();
    for (auto &r : regions) {
        check(r.is_array() && r.size() == 4, "Expected [x,y,w,h]");
        int x = integer(r[0], "x", 0), y = integer(r[1], "y", 0);
        check(x + integer(r[2], "width") <= d.width && y + integer(r[3], "height") <= d.height,
              "Region outside canvas");
    }
    if (mode == "validate")
        return result;
    auto image = pixels(job.render());
    auto sample = thumb(image, side);
    result["stats"] = stats(sample);
    if (!run)
        return result;
    if (assess)
        result["quality"] = assessment(result.at("before"), result.at("stats"));
    writeImage("preview.png", sample);
    int i = 0;
    for (auto &r : regions)
        writeImage(QString("region-%1.png").arg(i++), image.copy(r[0], r[1], r[2], r[3]));
    for (auto &fmt : seen) {
        if (fmt == "png16")
            writeImage("result-16.png", pixels(job.deep()));
        else
            writeImage(qs("result." + fmt), image, quality);
    }
    return result;
}
} // namespace agent
int main(int argc, char **argv) {
    using namespace agent;
    int step = -1;
    try {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QGuiApplication app(argc, argv);
        QImageReader::setAllocationLimit(800);
        string data;
        char buffer[8192];
        while (cin.read(buffer, sizeof buffer) || cin.gcount()) {
            data.append(buffer, cin.gcount());
            check(data.size() <= 8 * 1024 * 1024, "Recipe exceeds 8 MiB");
        }
        auto result = execute(Fields(parse(data)), step);
        cout << result.dump() << endl;
        return 0;
    } catch (const exception &e) {
        J err = {{"ok", false}, {"error", e.what()}};
        if (step >= 0)
            err["step"] = step;
        cout << err.dump(-1, ' ', false, J::error_handler_t::replace) << endl;
        return 1;
    }
}
