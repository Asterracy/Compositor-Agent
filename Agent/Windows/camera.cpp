#include "agent.h"

namespace agent {
using namespace filters;
CameraRawSettings camera(Fields &f, Image src) {
    CameraRawSettings c;
    auto read = [](Fields &row, initializer_list<pair<string, double *>> keys) {
        for (auto [key, p] : keys)
            *p = row.num(key, *p);
    };
    read(f, {{"exposure", &c.exposure},
             {"contrast", &c.contrast},
             {"highlights", &c.highlights},
             {"shadows", &c.shadows},
             {"whites", &c.whites},
             {"blacks", &c.blacks},
             {"vibrance", &c.vibrance},
             {"saturation", &c.saturation},
             {"texture", &c.texture},
             {"clarity", &c.clarity},
             {"dehaze", &c.dehaze},
             {"vignette", &c.vignetteAmount},
             {"vignetteMidpoint", &c.vignetteMidpoint},
             {"vignetteRoundness", &c.vignetteRoundness},
             {"vignetteFeather", &c.vignetteFeather},
             {"vignetteHighlights", &c.vignetteHighlights},
             {"glow", &c.glow},
             {"glowRange", &c.glowRange},
             {"glowSpread", &c.glowSpread},
             {"glowWarmth", &c.glowWarmth},
             {"grain", &c.grainAmount},
             {"grainSize", &c.grainSize},
             {"grainRoughness", &c.grainRoughness}});
    if (f.flag("autoBalance")) {
        auto v = CameraRawSettings::autoBalance(*src, {});
        check(v.has_value(), "Cannot estimate white balance");
        tie(c.temperature, c.tint) = *v;
    } else
        read(f, {{"temperature", &c.temperature}, {"tint", &c.tint}});
    c.glowStyle = CameraRawGlowStyle(f.choice("glowStyle", {"Diffusion", "Bloom", "Halation"}));
    c.vignetteStyle = CameraRawVignetteStyle(
        f.choice("vignetteStyle", {"Highlight Priority", "Color Priority", "Paint Overlay"}));
    auto &d = c.detail;
    read(f, {{"sharpen", &d.sharpenAmount},
             {"sharpenRadius", &d.sharpenRadius},
             {"sharpenDetail", &d.sharpenDetail},
             {"sharpenMasking", &d.sharpenMasking},
             {"denoise", &d.noiseLuminance},
             {"colorDenoise", &d.noiseColor},
             {"noiseLuminanceDetail", &d.noiseLuminanceDetail},
             {"noiseLuminanceContrast", &d.noiseLuminanceContrast},
             {"noiseColorDetail", &d.noiseColorDetail},
             {"noiseColorSmoothness", &d.noiseColorSmoothness}});
    if (f.has("mixer")) {
        Fields m(f.take("mixer"));
        for (int i = 0; i < 8; i++) {
            auto k = c.mixer.names[i];
            if (m.has(k)) {
                Fields v(m.take(k));
                read(v, {{"hue", &c.mixer.hue[i]},
                         {"saturation", &c.mixer.saturation[i]},
                         {"luminance", &c.mixer.luminance[i]}});
                v.finish();
            }
        }
        m.finish();
    }
    for (auto &item : f.array("pointColors", 8)) {
        Fields p(item);
        CameraRawPointColor v;
        v.hue = number(p.take("hue"), "hue", 0, 360);
        read(p, {{"saturation", &v.saturation},
                 {"luminance", &v.luminance},
                 {"hueShift", &v.hueShift},
                 {"saturationShift", &v.saturationShift},
                 {"luminanceShift", &v.luminanceShift},
                 {"hueRange", &v.hueRange},
                 {"saturationRange", &v.saturationRange},
                 {"luminanceRange", &v.luminanceRange}});
        p.finish();
        c.mixer.points.push_back(v);
    }
    if (f.has("grading")) {
        Fields g(f.take("grading"));
        auto &a = c.grading;
        auto wheel = [&](string k, CameraRawGradeWheel &w) {
            if (g.has(k)) {
                Fields v(g.take(k));
                read(v, {{"hue", &w.hue}, {"saturation", &w.saturation}, {"luminance", &w.luminance}});
                v.finish();
            }
        };
        wheel("shadows", a.shadows);
        wheel("midtones", a.midtones);
        wheel("highlights", a.highlights);
        wheel("global", a.global);
        read(g, {{"blending", &a.blending}, {"balance", &a.balance}});
        g.finish();
    }
    if (f.has("geometry")) {
        Fields g(f.take("geometry"));
        auto &a = c.geometry;
        read(g, {{"vertical", &a.vertical},
                 {"horizontal", &a.horizontal},
                 {"rotate", &a.rotate},
                 {"aspect", &a.aspect},
                 {"scale", &a.scale},
                 {"offsetX", &a.offsetX},
                 {"offsetY", &a.offsetY}});
        a.projection = CameraRawProjection(g.choice("projection", {"Perspective", "Rectilinear"}));
        for (auto &line : g.array("guides", 4)) {
            check(line.is_array() && line.size() == 4, "Expected guide endpoints");
            for (auto &v : line)
                number(v, "guide", 0, 1);
            a.guides.push_back({line[0], line[1], line[2], line[3]});
            a.upright = CameraRawUpright::Guided;
        }
        g.finish();
    }
    if (f.has("optics")) {
        Fields g(f.take("optics"));
        auto &a = c.optics;
        a.enableLensProfile = g.flag("enableLensProfile");
        a.removeChromaticAberration = g.flag("removeChromaticAberration");
        read(g, {{"profileDistortion", &a.profileDistortion},
                 {"profileVignetting", &a.profileVignetting},
                 {"distortion", &a.distortion},
                 {"purpleAmount", &a.purpleAmount},
                 {"purpleHueLow", &a.purpleHueLow},
                 {"purpleHueHigh", &a.purpleHueHigh},
                 {"greenAmount", &a.greenAmount},
                 {"greenHueLow", &a.greenHueLow},
                 {"greenHueHigh", &a.greenHueHigh},
                 {"vignetteAmount", &a.vignetteAmount},
                 {"vignetteMidpoint", &a.vignetteMidpoint}});
        g.finish();
    }
    if (f.has("calibration")) {
        Fields g(f.take("calibration"));
        auto &a = c.calibration;
        if (g.has("process"))
            a.process = CameraRawProcess(1 + g.choice("process", {"Version 1", "Version 2", "Version 3",
                                                                  "Version 4", "Version 5", "Version 6"}));
        read(g, {{"shadowTint", &a.shadowTint},
                 {"redHue", &a.redHue},
                 {"redSaturation", &a.redSaturation},
                 {"greenHue", &a.greenHue},
                 {"greenSaturation", &a.greenSaturation},
                 {"blueHue", &a.blueHue},
                 {"blueSaturation", &a.blueSaturation}});
        g.finish();
    }
    if (f.has("curve")) {
        Fields g(f.take("curve"));
        auto &a = c.curve;
        read(g, {{"shadows", &a.shadows},
                 {"darks", &a.darks},
                 {"lights", &a.lights},
                 {"highlights", &a.highlights},
                 {"shadowSplit", &a.shadowSplit},
                 {"darkSplit", &a.darkSplit},
                 {"lightSplit", &a.lightSplit},
                 {"refineSaturation", &a.refineSaturation}});
        auto curve = [&](string k, vector<Point> &points) {
            if (!g.has(k))
                return;
            points.clear();
            for (auto &p : g.array(k, 32, 2)) {
                check(p.is_array() && p.size() == 2, "Expected curve pairs");
                Point v{number(p[0], k, 0, 1), number(p[1], k, 0, 1)};
                check(points.empty() ? v.x == 0 : v.x > points.back().x, "Invalid camera curve x");
                points.push_back(v);
            }
            check(points.back().x == 1, "Missing curve endpoint");
        };
        curve("rgb", a.rgb);
        curve("red", a.red);
        curve("green", a.green);
        curve("blue", a.blue);
        g.finish();
    }
    check(c.isValid() && c.normalized() == c, "Camera control outside native range");
    return c;
}
} // namespace agent
