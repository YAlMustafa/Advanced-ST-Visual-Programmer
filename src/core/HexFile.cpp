#include "HexFile.h"
#include <QFileInfo>
#include <algorithm>
#include <map>

namespace ast::HexFile {

static int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int hexByte(const QByteArray &s, int i, int line) {
    if (i + 1 >= s.size()) throw FormatError(QStringLiteral("record truncated"), line);
    int h = hexNibble(s[i]), l = hexNibble(s[i + 1]);
    if (h < 0 || l < 0) throw FormatError(QStringLiteral("invalid hex digit"), line);
    return (h << 4) | l;
}

Image normalize(Image chunks) {
    // Paint bytes into an ordered map of runs; simple & robust for MCU-sized images.
    std::map<uint32_t, uint8_t> bytes;
    for (const auto &c : chunks)
        for (int i = 0; i < c.bytes.size(); ++i) bytes[c.addr + uint32_t(i)] = uint8_t(c.bytes[i]);
    Image out;
    for (auto it = bytes.begin(); it != bytes.end(); ++it) {
        if (out.isEmpty() || out.back().end() != it->first) {
            Segment s; s.addr = it->first; out.push_back(s);
        }
        out.back().bytes.append(char(it->second));
    }
    return out;
}

Image parseIntelHex(const QByteArray &text) {
    Image chunks;
    uint32_t base = 0;
    const auto lines = text.split('\n');
    for (int n = 0; n < lines.size(); ++n) {
        QByteArray line = lines[n].trimmed();
        const int ln = n + 1;
        if (line.isEmpty()) continue;
        if (line[0] != ':') throw FormatError(QStringLiteral("record must start with ':'"), ln);
        int len = hexByte(line, 1, ln);
        if (line.size() < 11 + len * 2) throw FormatError(QStringLiteral("record too short"), ln);
        int sum = 0;
        for (int i = 1; i < 11 + len * 2; i += 2) sum = (sum + hexByte(line, i, ln)) & 0xff;
        if (sum != 0) throw FormatError(QStringLiteral("checksum mismatch"), ln);
        uint32_t addr = uint32_t(hexByte(line, 3, ln) << 8 | hexByte(line, 5, ln));
        int type = hexByte(line, 7, ln);
        QByteArray data(len, 0);
        for (int i = 0; i < len; ++i) data[i] = char(hexByte(line, 9 + i * 2, ln));
        switch (type) {
        case 0x00: chunks.push_back({base + addr, data}); break;
        case 0x01: return normalize(chunks);
        case 0x02: base = uint32_t((uint8_t(data[0]) << 8) | uint8_t(data[1])) << 4; break;
        case 0x04: base = uint32_t((uint8_t(data[0]) << 8) | uint8_t(data[1])) << 16; break;
        case 0x03: case 0x05: break;
        default: throw FormatError(QStringLiteral("unknown record type %1").arg(type), ln);
        }
    }
    return normalize(chunks);
}

Image parseSRecord(const QByteArray &text) {
    Image chunks;
    const auto lines = text.split('\n');
    for (int n = 0; n < lines.size(); ++n) {
        QByteArray line = lines[n].trimmed();
        const int ln = n + 1;
        if (line.isEmpty()) continue;
        if (line[0] != 'S' && line[0] != 's') throw FormatError(QStringLiteral("record must start with 'S'"), ln);
        char t = line.size() > 1 ? line[1] : '?';
        int count = hexByte(line, 2, ln);
        if (line.size() < 4 + count * 2) throw FormatError(QStringLiteral("record too short"), ln);
        int sum = 0;
        for (int i = 2; i < 4 + count * 2; i += 2) sum = (sum + hexByte(line, i, ln)) & 0xff;
        if (sum != 0xff) throw FormatError(QStringLiteral("checksum mismatch"), ln);
        int alen = t == '1' ? 2 : t == '2' ? 3 : t == '3' ? 4 : 0;
        if (!alen) continue; // S0 header, S5/S6 counts, S7..S9 start address
        uint32_t addr = 0;
        for (int i = 0; i < alen; ++i) addr = (addr << 8) | uint32_t(hexByte(line, 4 + i * 2, ln));
        int dlen = count - alen - 1;
        QByteArray data(dlen, 0);
        for (int i = 0; i < dlen; ++i) data[i] = char(hexByte(line, 4 + alen * 2 + i * 2, ln));
        chunks.push_back({addr, data});
    }
    return normalize(chunks);
}

ImageFormat detect(const QString &fileName, const QByteArray &content) {
    const QString ext = QFileInfo(fileName).suffix().toLower();
    if (ext == "hex" || ext == "ihx" || ext == "ihex") return ImageFormat::IntelHex;
    if (ext == "s19" || ext == "s28" || ext == "s37" || ext == "srec" || ext == "mot" || ext == "s8")
        return ImageFormat::SRecord;
    if (ext == "bin" || ext == "raw") return ImageFormat::Binary;
    QByteArray head = content.left(16).trimmed();
    if (head.startsWith(':')) return ImageFormat::IntelHex;
    if (head.size() > 1 && head[0] == 'S' && head[1] >= '0' && head[1] <= '9') return ImageFormat::SRecord;
    return ImageFormat::Binary;
}

Image parse(const QString &fileName, const QByteArray &content, uint32_t binBase, ImageFormat *fmtOut) {
    ImageFormat f = detect(fileName, content);
    if (fmtOut) *fmtOut = f;
    switch (f) {
    case ImageFormat::IntelHex: return parseIntelHex(content);
    case ImageFormat::SRecord: return parseSRecord(content);
    case ImageFormat::Binary: break;
    }
    Image img;
    if (!content.isEmpty()) img.push_back({binBase, content});
    return img;
}

static void appendHex(QByteArray &s, int v) {
    static const char *d = "0123456789ABCDEF";
    s.append(d[(v >> 4) & 0xf]);
    s.append(d[v & 0xf]);
}

QByteArray writeIntelHex(const Image &img, int recLen) {
    QByteArray out;
    int upper = -1;
    auto rec = [&](int type, uint32_t addr, const char *data, int len) {
        QByteArray s(":");
        int sum = len + int((addr >> 8) & 0xff) + int(addr & 0xff) + type;
        appendHex(s, len); appendHex(s, int(addr >> 8) & 0xff); appendHex(s, int(addr) & 0xff); appendHex(s, type);
        for (int i = 0; i < len; ++i) { appendHex(s, uint8_t(data[i])); sum += uint8_t(data[i]); }
        appendHex(s, (-sum) & 0xff);
        out += s + "\r\n";
    };
    for (const auto &seg : img) {
        for (int off = 0; off < seg.bytes.size();) {
            uint32_t a = seg.addr + uint32_t(off);
            int hi = int(a >> 16);
            if (hi != upper) {
                char ext[2] = {char((hi >> 8) & 0xff), char(hi & 0xff)};
                rec(0x04, 0, ext, 2);
                upper = hi;
            }
            int room = int(0x10000 - (a & 0xffff));
            int n = std::min({recLen, int(seg.bytes.size()) - off, room});
            rec(0x00, a & 0xffff, seg.bytes.constData() + off, n);
            off += n;
        }
    }
    out += ":00000001FF\r\n";
    return out;
}

QByteArray writeSRecord(const Image &img, int recLen) {
    uint32_t maxAddr = 0;
    for (const auto &s : img) if (!s.bytes.isEmpty()) maxAddr = std::max(maxAddr, s.end() - 1);
    const int alen = maxAddr > 0xffffff ? 4 : maxAddr > 0xffff ? 3 : 2;
    const char type = alen == 2 ? '1' : alen == 3 ? '2' : '3';
    const char term = alen == 2 ? '9' : alen == 3 ? '8' : '7';
    QByteArray out;
    auto rec = [&](char t, uint32_t addr, int al, const char *data, int len) {
        int count = al + len + 1, sum = count;
        QByteArray s("S"); s.append(t); appendHex(s, count);
        for (int i = al - 1; i >= 0; --i) { int b = int(addr >> (i * 8)) & 0xff; appendHex(s, b); sum += b; }
        for (int i = 0; i < len; ++i) { appendHex(s, uint8_t(data[i])); sum += uint8_t(data[i]); }
        appendHex(s, ~sum & 0xff);
        out += s + "\r\n";
    };
    const QByteArray hdr("AST Programmer");
    rec('0', 0, 2, hdr.constData(), int(hdr.size()));
    int count = 0;
    for (const auto &seg : img)
        for (int off = 0; off < seg.bytes.size(); off += recLen, ++count)
            rec(type, seg.addr + uint32_t(off), alen, seg.bytes.constData() + off,
                std::min(recLen, int(seg.bytes.size()) - off));
    if (count <= 0xffff) rec('5', uint32_t(count), 2, nullptr, 0);
    rec(term, 0, alen, nullptr, 0);
    return out;
}

uint32_t crc32(const QByteArray &data) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t crc = 0xffffffffu;
    for (char ch : data) crc = table[(crc ^ uint8_t(ch)) & 0xff] ^ (crc >> 8);
    return crc ^ 0xffffffffu;
}

uint16_t sum16(const QByteArray &data) {
    uint32_t s = 0;
    for (char ch : data) s += uint8_t(ch);
    return uint16_t(s & 0xffff);
}

QString formatName(ImageFormat f) {
    switch (f) {
    case ImageFormat::IntelHex: return QStringLiteral("Intel HEX");
    case ImageFormat::SRecord: return QStringLiteral("Motorola S-record");
    case ImageFormat::Binary: return QStringLiteral("Binary");
    }
    return {};
}

} // namespace ast::HexFile
