#pragma once
#include "core/Document.h"
#include "effects/Adjustments.h"
#include "filters/CameraRaw.h"
#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

namespace agent {
using namespace compositor;
using namespace std;
using J = nlohmann::json;
using Image = shared_ptr<const Raster>;
using Gray = shared_ptr<const GrayRaster>;
inline void check(bool ok, string why) {
    if (!ok)
        throw runtime_error(why);
}
inline QString qs(const string &s) {
    return QString::fromStdString(s);
}
inline void surface(int w, int h) {
    check(w > 0 && w <= 30000 && h > 0 && h <= 30000 && int64_t(w) * h <= 100000000,
          "Image exceeds pixel budget");
}
inline double number(const J &value, string key, double low = -1e6, double high = 1e6) {
    check(value.is_number(), key + " must be numeric");
    double v = value.get<double>();
    check(v >= low && v <= high, key + " out of range");
    return v;
}
inline int integer(const J &value, string key, int low = 1, int high = 30000) {
    check(value.is_number_integer(), key + " must be an integer");
    return int(number(value, key, low, high));
}
inline string str(const J &v) {
    check(v.is_string(), "Expected string");
    auto s = v.get<string>();
    check(s.find('\0') == string::npos, "NUL in string");
    return s;
}
struct Fields {
    J data;
    explicit Fields(J v) : data(move(v)) { check(data.is_object(), "Expected object"); }
    bool has(string k) const { return data.contains(k); }
    J take(string k) {
        check(has(k), "Missing " + k);
        J v = move(data.at(k));
        data.erase(k);
        return v;
    }
    J take(string k, J def) { return has(k) ? take(k) : def; }
    string text(string k) { return str(take(k)); }
    string text(string k, string def) { return str(take(k, def)); }
    bool flag(string k, bool def = false) {
        J v = take(k, def);
        check(v.is_boolean(), k + " must be boolean");
        return v.get<bool>();
    }
    double num(string k, double def, double low = -1e6, double high = 1e6) {
        return number(take(k, def), k, low, high);
    }
    int dim(string k, int def = 0, int high = 30000) { return integer(take(k, def), k, 1, high); }
    int choice(string k, vector<string> options) {
        auto v = text(k, options.front());
        auto i = find(options.begin(), options.end(), v);
        check(i != options.end(), "Unknown " + k + ": " + v);
        return int(i - options.begin());
    }
    QColor color(string k, string def = "#ffffff") {
        auto s = text(k, def);
        if (s.size() == 6)
            s = "#" + s;
        check(s.size() == 7 && s[0] == '#' &&
                  s.find_first_not_of("0123456789abcdefABCDEF", 1) == string::npos,
              "Invalid " + k);
        return QColor::fromString(qs(s));
    }
    J array(string k, size_t limit, size_t minSize = 0) {
        J v = take(k, J::array());
        check(v.is_array() && v.size() >= minSize && v.size() <= limit, "Invalid array " + k);
        return v;
    }
    void finish() const {
        if (!data.empty())
            throw runtime_error("Unsupported or unexpected field: " + data.begin().key());
    }
};
Point point(const J &);
J parse(const string &);
Image raster(const QImage &);
QImage pixels(Image);
QImage pixels(shared_ptr<const DeepImage>);
Gray gray(QImage);
QImage grayImage(Gray);
bool isRaw(QString);
Layer develop(QString, Fields, int, J &);
Layer decode(QString);
Layer imageLayer(QImage);
void pdf(const QImage &, double);
void exr(const DeepImage &);
void writeImage(QString, QImage, int quality = 94);
QImage thumb(QImage, int side);
J stats(QImage);
J assessment(const J &, const J &);
J toV14(const string &);
string fromV14(J);
string adjustment(string, Fields &);
string autoLevels(Image, Fields &);
J rgb(QColor);
LayerEffects styles(Fields, bool);
J styleRecord(const LayerEffects &);
uint32_t seed(Fields &);
filters::CameraRawSettings camera(Fields &, Image);
struct Job {
    Document d;
    string active;
    string proxyBase; // Eight-bit draft of a 16-bit RAW layer, never a direct paint target.
    J warnings = J::array(), extra = J::object();
    Job() { d.id = newId(); }
    Image render() const { return SoftwareRenderer().render(d, 0, 0, d.width, d.height); }
    shared_ptr<const DeepImage> deep() const {
        // Avoid half-float quantization for an untouched integer layer.
        if (d.layers.size() == 1) {
            const auto &l = d.layers.front();
            if (l.deep && l.visible && l.opacity == 1 && !l.mask && l.maskSourceId.empty() &&
                !l.effects.active() && l.deep->width == d.width && l.deep->height == d.height &&
                l.transform == Transform{0, 0, double(d.width), double(d.height)})
                return l.deep;
        }
        auto result = SoftwareRenderer().renderDeep(d, 0, 0, d.width, d.height);
        return result->isHdr() ? hdrTo16Bit(*result) : result;
    }
    Layer &findLayer(string);
    void add(Layer);
    void scale(Fields &);
    void command(string, Fields &);
    void trim(Fields &);
    void loadProject(QString, bool);
    void saveProject(QString) const;
    Gray selection(Fields, Layer &, bool region = false);
    void extract(J &, const J &, bool masks, bool run);
    void retouch(string, Fields &);
    void apply(Fields &);
    void options(Fields &, Layer &);
    J describe() const;
};
} // namespace agent
