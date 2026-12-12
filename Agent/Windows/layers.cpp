#include "agent.h"
#include "layers/LayerOperations.h"

namespace agent {
void Job::command(string op, Fields &f) {
    if (op == "move") {
        auto id = findLayer(f.text("target")).id;
        bool above = f.has("above");
        check(above != f.has("below"), "Choose above or below");
        auto anchor = findLayer(f.text(above ? "above" : "below")).id;
        auto it = [&](string key) {
            return find_if(d.layers.begin(), d.layers.end(), [&](auto &l) { return l.id == key; });
        };
        auto l = *it(id);
        check(id != anchor && l.parentId == it(anchor)->parentId, "Expected distinct siblings");
        d.layers.erase(it(id));
        d.layers.insert(it(anchor) + (above ? 1 : 0), l);
        return;
    }
    if (op == "copyMask" || op == "toggleMaskLink") {
        auto &l = findLayer(f.text("target"));
        if (op == "copyMask") {
            auto &source = findLayer(f.text("from"));
            check(source.mask && source.id != l.id, "Expected a distinct masked layer");
            l.mask = Mask{source.mask->raster};
        } else {
            check(bool(l.mask), "Missing mask");
            l.mask->linked = !l.mask->linked;
            if (l.mask->linked)
                l.mask->placement.reset();
            else
                l.mask->placement = l.transform;
        }
        active = l.id;
        return;
    }
    layers::SelectionState selection;
    auto targets = f.has("targets") ? f.array("targets", 256, 1) : J::array({f.text("target")});
    set<string> ids;
    for (auto &key : targets) {
        auto id = findLayer(str(key)).id;
        check(ids.insert(id).second, "Duplicate layer target");
        selection.ids.push_back(id);
        selection.primary = id;
    }
    layers::EditResult result;
    if (op == "wrap")
        result = layers::group(d, selection);
    else if (op == "ungroup")
        result = layers::ungroup(d, selection);
    else if (op == "merge")
        result = layers::merge(d, selection, SoftwareRenderer());
    else {
        vector<Layer> copies;
        map<string, string> remap;
        for (auto &id : selection.ids) {
            for (auto &child : layers::descendants(d, id))
                ids.insert(child);
        }
        for (auto &l : d.layers)
            if (ids.contains(l.id))
                remap[l.id] = newId();
        for (auto l : d.layers) {
            copies.push_back(l);
            if (!ids.contains(l.id))
                continue;
            l.id = remap.at(l.id);
            if (remap.contains(l.parentId))
                l.parentId = remap.at(l.parentId);
            if (remap.contains(l.maskSourceId))
                l.maskSourceId = remap.at(l.maskSourceId);
            l.name += " copy";
            copies.push_back(l);
        }
        d.layers = move(copies);
        active = remap.at(selection.primary);
    }
    if (op != "duplicate") {
        check(result.changed, "Cannot " + op + " selected layers");
        d = move(result.document);
        active = result.selection.primary;
    }
    if (op != "ungroup" && f.has("name"))
        findLayer(active).name = f.text("name");
}
void Job::trim(Fields &f) {
    int mode =
        f.choice("basedOn", {"Transparent Pixels", "Top Left Pixel Color", "Bottom Right Pixel Color"});
    int tolerance = integer(f.take("tolerance", 0), "tolerance", 0, 255);
    auto img = render();
    int w = d.width, h = d.height;
    auto ref = mode == 1 ? img->pixel(0, 0) : img->pixel(w - 1, h - 1);
    int left = w, top = h, right = 0, bottom = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            auto p = img->pixel(x, y);
            int distance =
                mode ? max({abs(p.r - ref.r), abs(p.g - ref.g), abs(p.b - ref.b), abs(p.a - ref.a)}) : p.a;
            if (distance <= tolerance)
                continue;
            left = min(left, x);
            top = min(top, y);
            right = max(right, x + 1);
            bottom = max(bottom, y + 1);
        }
    check(right > left, "Nothing to trim");
    if (!f.flag("left", true))
        left = 0;
    if (!f.flag("top", true))
        top = 0;
    if (!f.flag("right", true))
        right = w;
    if (!f.flag("bottom", true))
        bottom = h;
    d.width = right - left;
    d.height = bottom - top;
    for (auto &l : d.layers) {
        l.transform.x -= left;
        l.transform.y -= top;
        if (l.mask && l.mask->placement) {
            l.mask->placement->x -= left;
            l.mask->placement->y -= top;
        }
    }
    for (auto &g : d.guides)
        g.position -= g.horizontal ? top : left;
}
} // namespace agent
