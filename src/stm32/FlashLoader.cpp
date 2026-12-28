#include "FlashLoader.h"
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace ast::stm32 {

FlashLoader FlashLoader::parse(const QByteArray &bytes) {
    ElfFile elf;
    try {
        elf = ElfFile::parse(bytes);
    } catch (const FormatError &e) {
        throw LinkError(QStringLiteral("The flash loader is damaged: %1").arg(QString::fromStdString(e.what())));
    }
    FlashLoader l;
    l.m_functions = elf.functions;
    const uint32_t infoAddr = elf.objects.value(QStringLiteral("StorageInfo"), 0xFFFFFFFF);
    uint32_t lo = 0xFFFFFFFF, hi = 0;
    QVector<const ElfSegment *> code;
    for (const ElfSegment &s : std::as_const(elf.segments)) {
        const bool holdsInfo = infoAddr >= s.vaddr && infoAddr - s.vaddr < s.memSize;
        if (holdsInfo && s.bytes.size() - qsizetype(infoAddr - s.vaddr) >= 128) {
            const char *p = s.bytes.constData() + (infoAddr - s.vaddr);
            const qsizetype avail = s.bytes.size() - qsizetype(infoAddr - s.vaddr);
            Storage &st = l.m_storage;
            st.name = QString::fromLatin1(p, qstrnlen(p, 100)).trimmed();
            st.addr = qFromLittleEndian<quint32>(p + 104);
            st.size = qFromLittleEndian<quint32>(p + 108);
            st.page = qFromLittleEndian<quint32>(p + 112);
            st.erased = uint8_t(p[116]);
            for (qsizetype o = 120; o + 8 <= std::min<qsizetype>(avail, 200); o += 8) {
                const int count = int(qFromLittleEndian<quint32>(p + o));
                const uint32_t size = qFromLittleEndian<quint32>(p + o + 4);
                if (!count || !size) break;
                st.sectors.push_back({count, size});
            }
        }
        // The description block is only read by the PC, except when it is part of the program itself.
        if (holdsInfo && s.memSize <= 0x200) continue;
        code.push_back(&s);
        lo = std::min(lo, s.vaddr);
        hi = std::max(hi, s.vaddr + s.memSize);
    }
    // Uninitialised variables are not part of a segment: only the section list tells where they are.
    for (const auto &a : std::as_const(elf.allocated))
        if (a.first >= lo && a.first < hi + 0x4000 && !(infoAddr >= a.first && infoAddr - a.first < a.second && a.second <= 0x200)) hi = std::max(hi, a.first + a.second);
    if (code.isEmpty() || hi - lo > 0x100000 || !l.has("Init") || !l.has("Write"))
        throw LinkError(QStringLiteral("The flash loader has an unknown layout"));
    l.m_link = l.m_base = lo;
    l.m_blob = QByteArray(qsizetype(hi - lo + 3) & ~3, 0);
    for (const ElfSegment *s : code) memcpy(l.m_blob.data() + (s->vaddr - lo), s->bytes.constData(), size_t(s->bytes.size()));
    return l;
}

} // namespace ast::stm32
