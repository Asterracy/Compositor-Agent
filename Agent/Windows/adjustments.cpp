#include "agent.h"
#include "effects_tools/Levels.h"

namespace agent {
static const map<string, string> kinds = {
    {"hsl", "Hue/Saturation"}, {"levels", "Levels"},         {"curves", "Curves"},
    {"exposure", "Exposure"},  {"gradient", "Gradient Map"}, {"grain", "Grain"},
    {"invert", "Invert"},      {"bw", "Black & White"},      {"balance", "Color Balance"},
    {"blur", "Gaussian Blur"}, {"motion", "Motion Blur"},    {"noise", "Add Noise"}};
static const map<string, string> tones = {
    {"shadow", "shadows"}, {"mid", "midtones"}, {"highlight", "highlights"}};
static const map<string, string> axes = {
    {"CyanRed", "cyanRed"}, {"MagentaGreen", "magentaGreen"}, {"YellowBlue", "yellowBlue"}};
static const map<string, string> filterKeys = {
    {"blurRadius", "radius"},  {"motionAngle", "angle"},      {"motionDistance", "distance"},
    {"noiseAmount", "amount"}, {"noiseGaussian", "gaussian"}, {"noiseMonochromatic", "monochromatic"},
    {"noiseSeed", "seed"}};
static J filterDefaults() {
    return {{"radius", 10},           {"angle", 0}, {"distance", 10}, {"amount", 10}, {"gaussian", false},
            {"monochromatic", false}, {"seed", 0}};
}
// The reference renderer's newer settings group the three spatial filters
// and the three color balance ranges differently from the v14 wire format.
J toV14(const string &json) {
    J a = parse(json);
    if (a.contains("filterSettings")) {
        for (auto [key, field] : filterKeys)
            a[key] = a.at("filterSettings").at(field);
        a.erase("filterSettings");
    }
    if (a.contains("colorBalanceSettings")) {
        auto &b = a.at("colorBalanceSettings");
        J flat = {{"preserveLuminosity", true}};
        for (auto [prefix, tone] : tones)
            for (auto [suffix, axis] : axes)
                flat[prefix + suffix] = b.at(tone).at(axis);
        b = flat;
    }
    return a;
}
string fromV14(J a) {
    string kind = str(a.at("kind"));
    check(any_of(kinds.begin(), kinds.end(), [&](auto &p) { return p.second == kind; }),
          "Unsupported adjustment " + kind);
    check(!a.contains("filterSettings") && !a.contains("filterLayerSettings"), "Expected v14 adjustment");
    static const set<string> supported = {"kind",
                                          "hue",
                                          "saturation",
                                          "lightness",
                                          "colorize",
                                          "levels",
                                          "curves",
                                          "exposureSettings",
                                          "gradientMapSettings",
                                          "grainSettings",
                                          "blackWhiteSettings",
                                          "colorBalanceSettings",
                                          "hsvSettings"};
    for (auto &[key, value] : a.items())
        check(supported.contains(key) || filterKeys.contains(key), "Unsupported adjustment field: " + key);
    J filter = filterDefaults();
    for (auto [key, field] : filterKeys)
        if (a.contains(key)) {
            filter[field] = a.at(key);
            a.erase(key);
        }
    if (kind == "Gaussian Blur" || kind == "Motion Blur" || kind == "Add Noise") {
        number(filter["radius"], "radius", .1, 250);
        number(filter["distance"], "distance", 1, 2000);
        number(filter["amount"], "amount", .1, 400);
        a["filterSettings"] = filter;
    }
    if (a.contains("colorBalanceSettings")) {
        auto &b = a.at("colorBalanceSettings");
        J nested;
        check(b.at("preserveLuminosity") == true, "Unsupported preserveLuminosity:false");
        for (auto [prefix, tone] : tones)
            for (auto [suffix, axis] : axes)
                nested[tone][axis] = b.at(prefix + suffix);
        b = nested;
    }
    if (a.contains("blackWhiteSettings"))
        check(a.at("blackWhiteSettings").at("tint") == false, "Tinted B&W unavailable");
    auto json = a.dump();
    effects::validateAdjustmentJson(json);
    return json;
}
J rgb(QColor c) {
    return {{"red", c.redF()}, {"green", c.greenF()}, {"blue", c.blueF()}};
}
uint32_t seed(Fields &f) {
    auto v = f.take("seed", 0);
    check(v.is_number_integer(), "Expected integer seed");
    return uint32_t(number(v, "seed", 0, 4294967295.));
}
string adjustment(string op, Fields &f) {
    check(kinds.contains(op), "Unsupported operation: " + op);
    J a = parse(effects::defaultAdjustmentJson(kinds.at(op)));
    if (op == "hsl") {
        for (auto k : {"hue", "saturation", "lightness"})
            a[k] = f.num(k, 0);
        a["colorize"] = f.flag("colorize");
    } else if (op == "levels" || op == "curves") {
        vector<string> names = {"RGB", "Red", "Green", "Blue"};
        int i = f.choice("channel", names);
        a[op]["channel"] = names[i];
        if (op == "levels") {
            auto &range = a[op]["ranges"][i];
            for (auto &[key, value] : range.items())
                value = f.num(key, value.get<double>());
        } else {
            J points = J::array();
            for (auto &pair : f.array("points", 32, 2)) {
                check(pair.is_array() && pair.size() == 2, "Expected curve pairs");
                points.push_back({{"x", pair[0]}, {"y", pair[1]}});
            }
            a[op]["channels"][i] = points;
        }
    } else if (op == "exposure") {
        a["exposureSettings"] = {
            {"exposure", f.num("exposure", 0)}, {"offset", f.num("offset", 0)}, {"gamma", f.num("gamma", 1)}};
    } else if (op == "gradient") {
        a["gradientMapSettings"] = {{"shadows", rgb(f.color("shadows", "#000000"))},
                                    {"highlights", rgb(f.color("highlights"))},
                                    {"reversed", false}};
    } else if (op == "grain") {
        a["grainSettings"] = {{"amount", f.num("amount", 25)},
                              {"size", f.num("size", 1.5)},
                              {"roughness", f.num("roughness", 50)},
                              {"seed", seed(f)}};
    } else if (op == "bw") {
        auto &b = a["blackWhiteSettings"];
        b = {{"reds", 40},     {"yellows", 60}, {"greens", 40},         {"cyans", 60},  {"blues", 20},
             {"magentas", 80}, {"tintHue", 40}, {"tintSaturation", 20}, {"tint", false}};
        for (auto k : {"reds", "yellows", "greens", "cyans", "blues", "magentas"})
            b[k] = f.num(k, b[k].get<double>());
        check(!f.flag("tint"), "B&W tint unavailable");
    } else if (op == "balance") {
        check(f.flag("preserveLuminosity", true), "Unsupported preserveLuminosity:false");
        for (auto [prefix, tone] : tones)
            for (auto [suffix, axis] : axes)
                a["colorBalanceSettings"][tone][axis] = f.num(prefix + suffix, 0);
    } else if (op != "invert") {
        auto s = filterDefaults();
        if (op == "blur")
            s["radius"] = number(f.take("radius"), "radius", .1, 250);
        if (op == "motion") {
            s["angle"] = f.num("angle", 0, -90, 90);
            s["distance"] = number(f.take("distance"), "distance", 1, 2000);
        }
        if (op == "noise") {
            s["amount"] = number(f.take("amount"), "amount", .1, 400);
            s["gaussian"] = f.flag("gaussian");
            s["monochromatic"] = f.flag("mono");
            s["seed"] = seed(f);
        }
        a["filterSettings"] = s;
    }
    auto json = a.dump();
    effects::validateAdjustmentJson(json);
    return json;
}
string autoLevels(Image src, Fields &f) {
    using namespace effects_tools;
    auto mode = LevelsAuto(f.choice("mode", {"Contrast", "Color", "Color + neutral midtones"}));
    return withLevelsSettings(effects::defaultAdjustmentJson("Levels"),
                              autoLevels(levelsHistogram(*src), mode));
}
} // namespace agent
