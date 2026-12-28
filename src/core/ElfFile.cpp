#include "ElfFile.h"
#include <QtEndian>

namespace ast {

namespace {
class Reader {
public:
    explicit Reader(const QByteArray &d) : m_d(d) {}
    template <class T> T get(quint64 off) const {
        need(off, sizeof(T));
        return qFromLittleEndian<T>(m_d.constData() + off);
    }
    QByteArray slice(quint64 off, quint64 len) const {
        need(off, len);
        return m_d.mid(qsizetype(off), qsizetype(len));
    }
    QString str(quint64 off) const {
        need(off, 1);
        const qsizetype e = m_d.indexOf('\0', qsizetype(off));
        return QString::fromLatin1(m_d.mid(qsizetype(off), (e < 0 ? m_d.size() : e) - qsizetype(off)));
    }

private:
    void need(quint64 off, quint64 len) const {
        if (off + len > quint64(m_d.size())) throw FormatError(QStringLiteral("ELF file is truncated"));
    }
    const QByteArray &m_d;
};
} // namespace

ElfFile ElfFile::parse(const QByteArray &content) {
    if (!looksLikeElf(content)) throw FormatError(QStringLiteral("not an ELF file"));
    Reader r(content);
    if (r.get<quint8>(4) != 1 || r.get<quint8>(5) != 1)
        throw FormatError(QStringLiteral("only 32-bit little-endian ELF files are supported"));
    ElfFile f;
    f.entry = r.get<quint32>(24);
    const quint32 phoff = r.get<quint32>(28), shoff = r.get<quint32>(32);
    const int phsize = r.get<quint16>(42), phnum = r.get<quint16>(44);
    const int shsize = r.get<quint16>(46), shnum = r.get<quint16>(48);
    for (int i = 0; i < phnum; ++i) {
        const quint64 p = quint64(phoff) + quint64(i) * phsize;
        if (r.get<quint32>(p) != 1) continue; // PT_LOAD
        ElfSegment s;
        s.vaddr = r.get<quint32>(p + 8);
        s.paddr = r.get<quint32>(p + 12);
        const quint32 fsz = r.get<quint32>(p + 16);
        s.memSize = r.get<quint32>(p + 20);
        s.executable = r.get<quint32>(p + 24) & 1;
        if (!s.memSize) continue;
        s.bytes = r.slice(r.get<quint32>(p + 4), fsz);
        f.segments.push_back(s);
    }
    for (int i = 0; i < shnum; ++i) {
        const quint64 s = quint64(shoff) + quint64(i) * shsize;
        if ((r.get<quint32>(s + 8) & 2) && r.get<quint32>(s + 20)) f.allocated.push_back({r.get<quint32>(s + 12), r.get<quint32>(s + 20)}); // SHF_ALLOC
        if (r.get<quint32>(s + 4) != 2) continue; // SHT_SYMTAB
        const quint32 off = r.get<quint32>(s + 16), size = r.get<quint32>(s + 20), link = r.get<quint32>(s + 24);
        const quint32 strOff = r.get<quint32>(quint64(shoff) + quint64(link) * shsize + 16);
        for (quint32 o = 0; o + 16 <= size; o += 16) {
            const quint8 info = r.get<quint8>(off + o + 12);
            if ((info >> 4) == 0 || r.get<quint16>(off + o + 14) == 0) continue; // local or undefined
            const QString name = r.str(quint64(strOff) + r.get<quint32>(off + o));
            const quint32 value = r.get<quint32>(off + o + 4);
            if ((info & 15) == 2) f.functions.insert(name, value);
            else if ((info & 15) == 1) f.objects.insert(name, value);
        }
    }
    return f;
}

Image ElfFile::toImage() const {
    Image img;
    for (const ElfSegment &s : segments)
        if (!s.bytes.isEmpty()) img.push_back({s.paddr, s.bytes});
    return HexFile::normalize(img);
}

} // namespace ast
