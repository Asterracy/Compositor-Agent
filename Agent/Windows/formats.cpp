#include "agent.h"
#include <QDataStream>
#include <QPainter>
#include <QPdfWriter>
#include <bit>
namespace agent {
void pdf(const QImage &image, double resolution) {
    QFile file("result.pdf");
    check(file.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Cannot create PDF");
    {
        QPdfWriter writer(&file);
        writer.setResolution(int(lround(resolution)));
        check(writer.setPageSize(QPageSize(QSizeF(image.size()) * (72. / resolution), QPageSize::Point,
                                           "Image", QPageSize::ExactMatch)),
              "Invalid PDF page size");
        writer.setPageMargins(QMarginsF(0, 0, 0, 0));
        QPainter p(&writer);
        check(p.isActive(), "PDF encoder unavailable");
        p.drawImage(QRect(0, 0, writer.width(), writer.height()), image);
        check(p.end(), "PDF draw failed");
    }
    check(file.flush() && file.size() > 0, "PDF write failed");
}
// OpenEXR v2, one uncompressed scanline per chunk, alphabetical planar HALF
// channels. The SDR renderer works in premultiplied sRGB, EXR in linear light.
void exr(const DeepImage &image) {
    static_assert(endian::native == endian::little);
    int w = image.width, h = image.height;
    QFile file("result.exr");
    check(file.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Cannot create EXR");
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint32(20000630) << quint32(2);
    auto bytes = [](auto v) { return QByteArray(reinterpret_cast<const char *>(&v), sizeof v); };
    auto attr = [&](QByteArray name, QByteArray type, QByteArray value) {
        stream.writeRawData(name.data(), name.size() + 1);
        stream.writeRawData(type.data(), type.size() + 1);
        stream << quint32(value.size());
        stream.writeRawData(value.data(), value.size());
    };
    QByteArray channels;
    for (char c : string("ABGR"))
        channels += QByteArray(1, c) + char(0) + bytes(1) + bytes(0) + bytes(1) + bytes(1);
    attr("channels", "chlist", channels + char(0));
    attr("compression", "compression", QByteArray(1, 0));
    auto window = bytes(0) + bytes(0) + bytes(w - 1) + bytes(h - 1);
    attr("dataWindow", "box2i", window);
    attr("displayWindow", "box2i", window);
    attr("lineOrder", "lineOrder", QByteArray(1, 0));
    attr("pixelAspectRatio", "float", bytes(1.f));
    attr("screenWindowCenter", "v2f", bytes(0.f) + bytes(0.f));
    attr("screenWindowWidth", "float", bytes(1.f));
    stream << quint8(0);
    quint64 start = file.pos() + 8 * h;
    for (int y = 0; y < h; y++)
        stream << quint64(start + quint64(y) * (8 + 8 * w));
    vector<uint16_t> row(4 * w);
    for (int y = 0; y < h; y++) {
        stream << qint32(y) << quint32(8 * w);
        for (int x = 0; x < w; x++) {
            auto p = image.pixel(x, y);
            auto a = p[3];
            row[x] = floatToHalf(a);
            for (int i = 0; i < 3; i++)
                row[(3 - i) * w + x] = floatToHalf(a > 0 ? float(srgbToLinear(p[i] / a) * a) : 0.f);
        }
        stream.writeRawData(reinterpret_cast<char *>(row.data()), 8 * w);
    }
    check(stream.status() == QDataStream::Ok && file.flush() &&
              quint64(file.size()) == start + quint64(h) * (8 + 8 * w),
          "EXR write failed");
}
} // namespace agent
