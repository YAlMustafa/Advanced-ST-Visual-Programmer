#pragma once
// Firmware image formats: Intel HEX, Motorola S-record (S19/S28/S37) and raw binary.
#include <QByteArray>
#include <QString>
#include <QVector>
#include <cstdint>
#include <stdexcept>

namespace ast {

struct Segment {
    uint32_t addr = 0;
    QByteArray bytes;
    uint32_t end() const { return addr + uint32_t(bytes.size()); }
};
using Image = QVector<Segment>;

enum class ImageFormat { IntelHex, SRecord, Binary, Elf };

class FormatError : public std::runtime_error {
public:
    FormatError(const QString &msg, int line = 0)
        : std::runtime_error((line ? QStringLiteral("Line %1: %2").arg(line).arg(msg) : msg).toStdString()),
          line(line) {}
    int line;
};

namespace HexFile {
ImageFormat detect(const QString &fileName, const QByteArray &content);
Image parseIntelHex(const QByteArray &text);
Image parseSRecord(const QByteArray &text);
/// Parse any supported file. Binary images are placed at `binBase`.
Image parse(const QString &fileName, const QByteArray &content, uint32_t binBase, ImageFormat *fmt = nullptr);

QByteArray writeIntelHex(const Image &img, int recLen = 16);
QByteArray writeSRecord(const Image &img, int recLen = 16);

/// Merge/sort chunks; later chunks override earlier overlapping bytes.
Image normalize(Image chunks);

uint32_t crc32(const QByteArray &data);
uint16_t sum16(const QByteArray &data);
QString formatName(ImageFormat f);
}

} // namespace ast
