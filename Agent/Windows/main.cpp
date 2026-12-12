#include "agent.h"
#include <QGuiApplication>
#include <QImageReader>
#include <iostream>
#ifdef _WIN32
// clang-format off
#include <windows.h>
#include <psapi.h>
// clang-format on
#else
#include <sys/resource.h>
#endif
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
    if (mode == "layers") {
        Job job;
        job.loadProject(qs(f.text("input")), true);
        f.finish();
        auto info = job.describe();
        info["metadataOnly"] = true;
        return info;
    }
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
    auto sources = f.array("sources", 32), masks = f.array("masks", 32);
    auto steps = f.array("steps", 256), regions = f.array("regions", 32);
    int side = f.dim("preview", 1200, 4096), quality = int(lround(f.num("quality", .94, 0, 1) * 100));
    bool before = f.flag("before"), assess = f.flag("assess", before);
    auto formats = f.take("exports", J::array({"comp", "png"}));
    check(formats.is_array(), "Expected exports array");
    set<string> seen;
    for (auto &v : formats) {
        string fmt = str(v);
        check((fmt == "exr" || fmt == "pdf" || fmt == "tiff" || fmt == "tiff16" || fmt == "comp" ||
               fmt == "png" || fmt == "jpg" || fmt == "png16") &&
                  seen.insert(fmt).second,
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
        if (path.endsWith(".psd", Qt::CaseInsensitive) || path.endsWith(".psb", Qt::CaseInsensitive))
            job.warnings.push_back("Photoshop import uses the merged RGB composite only.");
        check(raw || !limit, "Proxy requires RAW");
        if (path.endsWith(".comp", Qt::CaseInsensitive))
            job.loadProject(path, false);
        else {
            auto base =
                raw ? develop(path, Fields(f.take("raw", J::object())), limit, job.extra) : decode(path);
            if (limit)
                job.warnings.push_back(
                    job.extra.at("proxy").at("decode") == "full"
                        ? "Full decode fallback. Replay the saved recipe for final output."
                        : "Half-size draft only. Replay the saved recipe for final output.");
            base.name = "Base";
            d.width = base.raster->width;
            d.height = base.raster->height;
            job.add(move(base));
            if (limit)
                job.proxyBase = job.active;
        }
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
    // Align export validation with the v14 reader before encoding any layer.
    if (seen.contains("comp")) {
        uint64_t pixels = 0;
        for (const auto &layer : d.layers)
            if (layer.raster)
                pixels += uint64_t(layer.raster->width) * layer.raster->height;
        check(pixels <= 100000000, "v14 exceeds 100 MP of layers. Merge layers or omit comp.");
    }
    auto result = job.describe();
    for (auto &r : regions) {
        check(r.is_array() && r.size() == 4, "Expected [x,y,w,h]");
        int x = integer(r[0], "x", 0), y = integer(r[1], "y", 0);
        check(x + integer(r[2], "width") <= d.width && y + integer(r[3], "height") <= d.height,
              "Region outside canvas");
    }
    job.extract(result, masks, true, run);
    job.extract(result, sources, false, run);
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
    shared_ptr<const DeepImage> wide;
    if (seen.contains("exr") || seen.contains("png16") || seen.contains("tiff16"))
        wide = job.deep();
    for (auto &fmt : seen) {
        if (fmt == "comp") {
            job.saveProject("result.comp");
            result["projectReloaded"] = true;
        } else if (fmt == "png16")
            writeImage("result-16.png", pixels(wide));
        else if (fmt == "tiff16")
            writeImage("result-16.tiff", pixels(wide));
        else if (fmt == "pdf")
            pdf(image, d.resolution);
        else if (fmt == "exr")
            exr(*wide);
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
        if (result.contains("rawDecodeMs")) {
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS memory{};
            if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory))
                result["peakWorkingSetBytes"] = memory.PeakWorkingSetSize;
#else
            rusage memory{};
            if (getrusage(RUSAGE_SELF, &memory) == 0)
                result["peakWorkingSetBytes"] = memory.ru_maxrss * 1024LL;
#endif
        }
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
