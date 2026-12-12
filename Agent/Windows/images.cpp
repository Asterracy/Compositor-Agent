#include "agent.h"
#include <QColorSpace>
#include <QDataStream>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
namespace agent {
Image raster(const QImage &input) {
    auto i = input.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    surface(i.width(), i.height());
    return Raster::fromRgba(i.width(), i.height(), i.constBits(), i.bytesPerLine());
}
QImage pixels(Image a) {
    auto raw = a->rgba();
    return QImage(raw.data(), a->width, a->height, a->width * 4, QImage::Format_RGBA8888_Premultiplied)
        .copy();
}
QImage pixels(shared_ptr<const DeepImage> a) {
    check(!a->isHdr(), "Cannot export HDR as integer samples");
    return QImage(reinterpret_cast<const uchar *>(a->samples.data()), a->width, a->height, a->width * 8,
                  QImage::Format_RGBA64_Premultiplied)
        .copy();
}
Gray gray(QImage i) {
    i = i.convertToFormat(QImage::Format_Grayscale8);
    int w = i.width(), h = i.height();
    surface(w, h);
    auto m = make_shared<GrayRaster>();
    m->width = w;
    m->height = h;
    m->pixels.resize(size_t(w) * h);
    for (int y = 0; y < h; y++)
        memcpy(m->pixels.data() + size_t(y) * w, i.constScanLine(y), w);
    return m;
}
QImage grayImage(Gray m) {
    QImage out(m->width, m->height, QImage::Format_Grayscale8);
    check(!out.isNull(), "Mask allocation failed");
    for (int y = 0; y < m->height; y++)
        for (int x = 0; x < m->width; x++)
            out.scanLine(y)[x] = m->pixel(x, y);
    return out;
}
Layer imageLayer(QImage img) {
    Layer l;
    int w = img.width(), h = img.height();
    surface(w, h);
    check(img.format() != QImage::Format_RGBA16FPx4 && img.format() != QImage::Format_RGBX16FPx4 &&
              img.format() != QImage::Format_RGBA16FPx4_Premultiplied,
          "Floating-point input unavailable");
    if (img.depth() == 64 || img.format() == QImage::Format_Grayscale16) {
        auto i = img.convertToFormat(QImage::Format_RGBA64_Premultiplied);
        auto deep = makeDeep(w, h, DeepImage::Format::Unorm16);
        for (int y = 0; y < h; y++)
            memcpy(deep->at(0, y), i.constScanLine(y), size_t(w) * 8);
        l.deep = deep;
    } else
        check(img.depth() <= 32, "Ambiguous bit depth");
    l.raster = raster(img);
    return l;
}
// Read only the merged RGB composite. Do not infer alpha from extra channels.
static Layer photoshop(QFile &file) {
    QDataStream stream(&file);
    quint32 signature, w, h;
    quint16 version, channels, depth, mode, compression;
    stream >> signature >> version;
    stream.skipRawData(6);
    stream >> channels >> h >> w >> depth >> mode;
    check(signature == 0x38425053 && (version == 1 || version == 2) && channels == 3 && depth == 8 &&
              mode == 3,
          "Expected 8-bit, three-channel RGB PSD/PSB");
    surface(int(w), int(h));
    auto length = [&](bool wide) {
        if (wide) {
            quint64 v;
            stream >> v;
            return v;
        }
        quint32 v;
        stream >> v;
        return quint64(v);
    };
    for (int i = 0; i < 3; i++) {
        auto n = length(i == 2 && version == 2);
        check(n <= quint64(file.bytesAvailable()) && file.seek(file.pos() + qint64(n)),
              "Truncated Photoshop section");
    }
    stream >> compression;
    check(compression <= 1, "Expected raw or PackBits composite");
    vector<int> sizes(h * 3, int(w));
    if (compression)
        for (auto &count : sizes) {
            if (version == 1) {
                quint16 n;
                stream >> n;
                count = n;
            } else {
                auto n = length(false);
                check(n <= w * 3, "Invalid PackBits row");
                count = int(n);
            }
        }
    QImage image(int(w), int(h), QImage::Format_RGBA8888);
    check(!image.isNull(), "PSD allocation failed");
    image.fill(Qt::black);
    for (quint32 c = 0; c < 3; c++)
        for (quint32 y = 0; y < h; y++) {
            int count = sizes[c * h + y];
            auto data = file.read(count);
            check(data.size() == count, "Truncated Photoshop scanline");
            auto dst = image.scanLine(int(y));
            quint32 x = 0;
            for (int k = 0; k < count;) {
                int code = compression ? int(int8_t(data[k++])) : 0;
                if (code == -128)
                    continue;
                int n = 1 + abs(code);
                check(x + n <= w && k + (code < 0 ? 1 : n) <= count, "Invalid PackBits run");
                for (int i = 0; i < n; i++)
                    dst[4 * (x++) + c] = uint8_t(data[k + (code < 0 ? 0 : i)]);
                k += code < 0 ? 1 : n;
            }
            check(x == w, "Incomplete Photoshop row");
        }
    check(stream.status() == QDataStream::Ok, "Invalid Photoshop header");
    return imageLayer(image);
}
Layer decode(QString path) {
    QFile file(path);
    check(file.open(QIODevice::ReadOnly) && file.size() <= 512LL * 1024 * 1024,
          "Cannot open image or file too large");
    if (file.peek(4) == "8BPS")
        return photoshop(file);
    QImageReader reader(&file);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    auto format = reader.format();
    check(format == "png" || format == "jpeg" || format == "tiff",
          "Expected PNG/JPEG/TIFF or supported camera RAW");
    auto size = reader.size();
    surface(size.width(), size.height());
    auto img = reader.read();
    check(!img.isNull(), reader.errorString().toStdString());
    if (img.colorSpace().isValid())
        img.convertToColorSpace(QColorSpace::SRgb);
    return imageLayer(img);
}
void writeImage(QString path, QImage img, int quality) {
    bool jpg = path.endsWith(".jpg");
    if (jpg) {
        QImage white(img.size(), QImage::Format_RGB32);
        white.fill(Qt::white);
        {
            QPainter p(&white);
            p.drawImage(0, 0, img);
        }
        img = white;
    }
    check(!img.isNull(), "Empty output");
    QFile f(path);
    check(f.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Cannot create " + path.toStdString());
    QImageWriter w(&f, jpg ? "jpeg" : path.endsWith(".tiff") ? "tiff" : "png");
    if (jpg)
        w.setQuality(quality);
    check(w.write(img) && f.flush(), "Encoding failed: " + w.errorString().toStdString());
    f.close();
    auto verify = QImage(path);
    check(verify.size() == img.size() && (img.depth() != 64 || verify.depth() == 64),
          "Failed output verification");
}
QImage thumb(QImage img, int side) {
    int w = img.width(), h = img.height();
    double scale = min(1., double(side) / max(w, h));
    return img.scaled(max(1, int(lround(w * scale))), max(1, int(lround(h * scale))), Qt::IgnoreAspectRatio,
                      Qt::SmoothTransformation);
}
J stats(QImage img) {
    img = img.convertToFormat(QImage::Format_RGBA8888);
    int w = img.width(), h = img.height(), n = 0, light = 0, dark = 0, samples = 0;
    array<double, 3> sum{};
    array<int, 256> hist{};
    array<int, 16> bins{};
    vector<int> above(w, -1);
    double edge = 0;
    for (int y = 0; y < h; y++) {
        auto p = img.constScanLine(y);
        int left = -1;
        for (int x = 0; x < w; ++x, p += 4) {
            if (!p[3]) {
                above[x] = left = -1;
                continue;
            }
            ++n;
            for (int i = 0; i < 3; i++)
                sum[i] += p[i];
            int peak = max({p[0], p[1], p[2]});
            light += peak == 255;
            dark += peak <= 2;
            int l = (54 * p[0] + 183 * p[1] + 19 * p[2] + 128) / 256;
            hist[l]++;
            bins[l / 16]++;
            if (left >= 0 && above[x] >= 0) {
                edge += abs(l - left) + abs(l - above[x]);
                samples += 2;
            }
            above[x] = left = l;
        }
    }
    double count = max(1, n);
    for (auto &s : sum)
        s /= count;
    auto percentile = [&](int pct) {
        int accum = 0;
        for (int i = 0; i < 256; i++) {
            accum += hist[i];
            if (accum * 100 >= pct * n)
                return i;
        }
        return 255;
    };
    return {{"meanRGB", sum},
            {"sampleSize", {w, h}},
            {"visiblePixels", n},
            {"meanEdge", edge / max(1, samples)},
            {"luma16", bins},
            {"lumaP01P50P99", {percentile(1), percentile(50), percentile(99)}},
            {"anyChannel255Fraction", light / count},
            {"nearBlackFraction", dark / count}};
}
J assessment(const J &a, const J &b) {
    auto delta = [&](string k) { return b.at(k).get<double>() - a.at(k).get<double>(); };
    bool same = a.at("sampleSize") == b.at("sampleSize");
    J flags = J::array();
    if (!same)
        flags.push_back("geometry_changed");
    if (b.at("visiblePixels") == 0)
        flags.push_back("empty_output");
    double light = delta("anyChannel255Fraction"), dark = delta("nearBlackFraction"),
           edge = delta("meanEdge"), base = a.at("meanEdge");
    if (light > .01)
        flags.push_back("review_highlight_clipping");
    if (dark > .01)
        flags.push_back("review_shadow_loss");
    if (same && base > 1) {
        if (edge < -.25 * base)
            flags.push_back("review_softening");
        if (edge > .5 * base)
            flags.push_back("review_sharpening_or_noise");
    }
    return {{"flags", flags},
            {"sameSampleSize", same},
            {"deltaChannel255PercentagePoints", 100 * light},
            {"deltaNearBlackPercentagePoints", 100 * dark},
            {"deltaMeanEdge", edge},
            {"basis", "Preview sRGB before steps vs after. Verify detail at full size."}};
}
} // namespace agent
