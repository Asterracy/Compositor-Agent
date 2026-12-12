#include "agent.h"
#include <chrono>
#include <filesystem>
// Include the pinned implementation in this TU to reuse its internal WB estimation,
// sensor-space gains, errors and transfer function. Its public preview path does a
// full development, so configure LibRaw before unpacking here instead.
#include "imaging/raw_develop.cpp"

namespace agent {
bool isRaw(QString path) {
    static const QStringList suffixes = {"arw", "cr2", "cr3", "dng", "nef", "nrw",
                                         "orf", "raf", "raw", "rw2", "pef"};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}
Layer develop(QString path, Fields settings, int limit, J &report) {
    using namespace compositor::imaging;
    auto start = chrono::steady_clock::now();
    auto raw = make_unique<LibRaw>();
    auto &data = raw->imgdata;
    data.rawparams.max_raw_memory_mb = 1100;
    auto ok = [](const char *stage, int code) {
        if (code != LIBRAW_SUCCESS)
            throw librawError(stage, code);
    };
    ok("open", raw->open_file(QFileInfo(path).filesystemFilePath().c_str()));
    auto sizes = data.sizes;
    surface(sizes.raw_width, sizes.raw_height);
    int w = sizes.width, h = sizes.height;
    if (sizes.flip & 4)
        swap(w, h);
    surface(w, h);
    auto &p = data.params;
    bool half = limit && data.idata.filters != 0 && max(w, h) >= 2 * limit;
    p.half_size = half;
    ok("unpack", raw->unpack());
    auto wb = estimateWhiteBalance(*raw);
    // Some DNGs expose ColorMatrix1 only in the DNG metadata. Use it for
    // the temperature estimate without changing LibRaw's processing matrix.
    if (!wb.usable && data.idata.dng_version) {
        auto &color = data.color;
        float saved[4][3];
        memcpy(saved, color.cam_xyz, sizeof saved);
        memcpy(color.cam_xyz, color.dng_color[0].colormatrix, sizeof saved);
        wb = estimateWhiteBalance(*raw);
        memcpy(color.cam_xyz, saved, sizeof saved);
    }
    J info = {{"supportsNoiseReduction", true},
              {"supportsLensCorrection", false},
              {"supportsHighlightRecovery", false},
              {"supportsWhiteBalance", wb.usable},
              {"orientationFlip", sizes.flip}};
    if (wb.usable) {
        info["temperature"] = wb.asShotKelvin;
        info["tint"] = wb.asShotTint;
    }
    report["asShot"] = info;
    p.output_color = 1;
    p.output_bps = 16;
    p.gamm[0] = p.gamm[1] = 1;
    p.no_auto_bright = 1;
    p.threshold = float(settings.num("noiseReduction", 0, 0, 1) * 100 * kRawNoiseThresholdScale);
    p.user_flip = -1;
    p.use_camera_wb = 1;
    if (settings.has("temperature") || settings.has("tint")) {
        check(wb.usable, "No usable camera white balance");
        auto gains = whiteBalanceMultipliers(
            wb.cameraXyz, settings.num("temperature", wb.asShotKelvin, kRawKelvinMin, kRawKelvinMax),
            settings.num("tint", wb.asShotTint, -kRawTintLimit, kRawTintLimit));
        p.use_camera_wb = 0;
        for (int i = 0; i < 4; i++)
            p.user_mul[i] = float(gains[i == 3 ? 1 : i]);
    }
    auto lut = srgbLookup16(exp2(settings.num("exposure", 0, -5, 5)));
    settings.finish();
    ok("process", raw->dcraw_process());
    int code = 0;
    unique_ptr<libraw_processed_image_t, MemImageDeleter> out(raw->dcraw_make_mem_image(&code));
    ok("bitmap", code);
    check(out && out->type == LIBRAW_IMAGE_BITMAP && out->colors == 3 && out->bits == 16,
          "Expected RGB16 from LibRaw");
    int dw = out->width, dh = out->height;
    surface(dw, dh);
    check(size_t(dw) * dh * 6 == out->data_size, "Ambiguous RAW layout");
    raw.reset();
    QImage img(dw, dh, limit ? QImage::Format_RGB32 : QImage::Format_RGBX64);
    check(!img.isNull(), "RAW allocation failed");
    for (int y = 0; y < dh; y++) {
        auto row = reinterpret_cast<const uint16_t *>(out->data) + size_t(y) * dw * 3;
        auto line = img.scanLine(y);
        for (int x = 0; x < dw; x++, row += 3) {
            auto color = QRgba64::fromRgba64(lut[row[0]], lut[row[1]], lut[row[2]], 65535);
            if (limit)
                reinterpret_cast<QRgb *>(line)[x] = color.toArgb32();
            else
                reinterpret_cast<QRgba64 *>(line)[x] = color;
        }
    }
    out.reset();
    if (limit) {
        bool reduced = half && dw == (w + 1) / 2 && dh == (h + 1) / 2;
        check(reduced || (dw == w && dh == h), "Cannot map this RAW sensor grid safely. Use preview.");
        img = thumb(img, limit);
        report["proxy"] = {{"original", {w, h}},
                           {"draft", {img.width(), img.height()}},
                           {"decode", reduced ? "half_size" : "full"},
                           {"decoded", {dw, dh}}};
    }
    report["rawDecodeMs"] = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
    return imageLayer(img);
}

void Job::scale(Fields &f) {
    if (!extra.contains("proxy"))
        return;
    auto original = extra.at("proxy").at("original");
    double x = d.width / original[0].get<double>(), y = d.height / original[1].get<double>(), s = sqrt(x * y);
    auto &row = f.data;
    auto op = str(row.at("op"));
    static const set<string> allowed = {
        "camera",     "stamp",        "heal",   "brush",   "clone",  "spot",          "smudge", "liquify",
        "blurBrush",  "gradientFill", "select", "remove",  "move",   "set",           "group",  "levels",
        "autoLevels", "hsl",          "bw",     "balance", "invert", "exposure",      "curves", "gradient",
        "blur",       "grain",        "motion", "noise",   "lens",   "tonalContrast", "bloom",  "vignette"};
    check(allowed.contains(op), "Use preview for layout edits or " + op);
    for (auto k : {"x", "y", "w", "h", "rotation", "flipX", "flipY", "effects"})
        check(!row.contains(k), "Use preview for transforms or effects");
    auto field = [](J &a, string key, double factor, double lo = -1e6, double hi = 1e6) {
        if (a.contains(key))
            a[key] = max(lo, number(a[key], key, lo, hi) * factor);
    };
    auto point = [&](J &p) {
        check(p.is_array() && p.size() == 2, "Expected coordinate pair");
        p[0] = number(p[0], "x") * x;
        p[1] = number(p[1], "y") * y;
    };
    if (op == "brush" || op == "clone" || op == "spot" || op == "smudge" || op == "liquify" ||
        op == "blurBrush" || op == "gradientFill") {
        for (auto &p : row.at("points"))
            point(p);
        if (op != "gradientFill") {
            if (!row.contains("diameter"))
                row["diameter"] = 40;
            field(row, "diameter", s, 2, 2000);
        }
        if (op == "clone")
            point(row.at("from"));
    }
    // Scale implicit brush and filter radii in the same grid as explicit radii.
    if (!row.contains("radius")) {
        if (op == "blurBrush")
            row["radius"] = 5;
        else if (op == "bloom")
            row["radius"] = 24;
        else if (op == "tonalContrast")
            row["radius"] = 16;
    }
    if (op == "blur" || op == "blurBrush")
        field(row, "radius", s, .1, 250);
    if (op == "bloom" || op == "tonalContrast")
        field(row, "radius", s, 1, op == "bloom" ? 150 : 100);
    if (op == "motion")
        field(row, "distance", s, 1, 2000);
    for (auto key : {"region", "mask"})
        if (row.contains(key)) {
            auto &m = row.at(key);
            field(m, "x", x);
            field(m, "y", y);
            field(m, "width", x, 1, 30000);
            field(m, "height", y, 1, 30000);
            field(m, "feather", s, 0, 1000);
            if (m.contains("points"))
                for (auto &p : m.at("points"))
                    point(p);
            if (m.contains("at"))
                point(m.at("at"));
        }
}
} // namespace agent
