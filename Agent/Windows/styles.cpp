#include "agent.h"
namespace agent {
LayerEffects styles(Fields f, bool project) {
    LayerEffects e;
    auto read = [&](string name, auto &fx, double opacity = 1., bool white = false) {
        if (!f.has(name))
            return;
        Fields a(f.take(name));
        e.specified = true;
        if (project) {
            check(a.flag("enabled", true), "Hidden layer effects cannot be preserved");
            auto channel = [&](string k) { return uint8_t(lround(number(a.take(k), k, 0, 1) * 255)); };
            fx.color = {channel("red"), channel("green"), channel("blue"), 255};
        } else {
            auto c = a.color("color", white ? "#ffffff" : "#000000");
            fx.color = {uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue()), 255};
        }
        fx.enabled = true;
        if constexpr (is_same_v<decay_t<decltype(fx)>, EffectStroke>) {
            check(a.num("opacity", 1, 0, 1) == 1 && !a.flag("inside"),
                  "Only opaque outside strokes are supported");
            fx.size = a.num("size", 4, 0, 24);
        } else {
            fx.opacity = a.num("opacity", opacity, 0, 1);
            if constexpr (is_same_v<decay_t<decltype(fx)>, EffectShadow>) {
                fx.angle = a.num("angle", 90, -360, 360);
                fx.distance = a.num("distance", name == "shadow" ? 20 : 10, 0, 5000);
                fx.size = a.num("blur", name == "shadow" ? 20 : 10, 0, 500);
            } else if constexpr (is_same_v<decay_t<decltype(fx)>, EffectGlow>) {
                fx.size = a.num("size", name == "outerGlow" ? 20 : 10, 0, 500);
            }
        }
        a.finish();
    };
    read("stroke", e.stroke);
    read(project ? "colorOverlay" : "overlay", e.colorOverlay);
    read("shadow", e.dropShadow, .5);
    read("innerShadow", e.innerShadow, .5);
    read("outerGlow", e.outerGlow, .75, true);
    read("innerGlow", e.innerGlow, .75, true);
    f.finish();
    return e;
}
J styleRecord(const LayerEffects &e) {
    J record = J::object();
    auto save = [&](string name, auto &fx) {
        if (!fx.enabled)
            return;
        auto &a = record[name];
        a = rgb(QColor(fx.color.r, fx.color.g, fx.color.b));
        if constexpr (is_same_v<decay_t<decltype(fx)>, EffectStroke>) {
            a["inside"] = false;
            a["opacity"] = 1;
            a["size"] = fx.size;
        } else {
            a["opacity"] = fx.opacity;
            if constexpr (is_same_v<decay_t<decltype(fx)>, EffectShadow>) {
                a["angle"] = fx.angle;
                a["distance"] = fx.distance;
                a["blur"] = fx.size;
            } else if constexpr (is_same_v<decay_t<decltype(fx)>, EffectGlow>)
                a["size"] = fx.size;
        }
    };
    save("stroke", e.stroke);
    save("shadow", e.dropShadow);
    save("innerShadow", e.innerShadow);
    save("colorOverlay", e.colorOverlay);
    save("innerGlow", e.innerGlow);
    save("outerGlow", e.outerGlow);
    return record;
}
} // namespace agent
