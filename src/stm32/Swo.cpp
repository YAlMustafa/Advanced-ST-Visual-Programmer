#include "Swo.h"
#include <algorithm>

namespace ast::stm32 {

QVector<ItmDecoder::Chunk> ItmDecoder::feed(const QByteArray &raw) {
    QVector<Chunk> out;
    for (char ch : raw) {
        const uint8_t b = uint8_t(ch);
        if (m_need) {                                   // payload of a source packet
            m_part.append(ch);
            if (--m_need) continue;
            if (!m_hw) {
                if (!out.isEmpty() && out.back().port == m_port) out.back().data += m_part;
                else out.push_back({m_port, m_part});
            }
            m_part.clear();
            continue;
        }
        if (m_continued) { m_continued = b & 0x80; continue; } // rest of a timestamp or extension packet
        if (b == 0) { ++m_zeros; continue; }
        const bool sync = b == 0x80 && m_zeros >= 5;    // 47 zero bits and a one
        m_zeros = 0;
        if (sync) continue;
        if (b == 0x70) { ++m_overflows; continue; }
        if (b & 3) {
            m_need = (b & 3) == 3 ? 4 : b & 3;
            m_hw = b & 4;
            m_port = b >> 3;
        } else m_continued = b & 0x80;                  // timestamps, extensions
    }
    return out;
}

int startSwo(CortexTarget &t, int coreHz, int baud, uint32_t ports) {
    DebugLink &l = t.link();
    if (!l.supportsSwo()) throw LinkError(QStringLiteral("This probe cannot receive the SWO trace. Use an ST-LINK with the SWO pin connected."));
    const uint32_t part = l.read32(0xE000ED00) >> 4 & 0xFFF;
    if (part == 0xC20 || part == 0xC60 || part == 0xD20) throw LinkError(QStringLiteral("The %1 core has no SWO trace").arg(t.info().cpu));
    if (coreHz < baud) throw LinkError(QStringLiteral("The SWO rate must be lower than the core clock"));
    const uint32_t div = std::clamp(uint32_t((coreHz + baud / 2) / baud), 1u, 8192u);
    const int real = coreHz / int(div);
    l.startSwo(real);
    l.write32(0xE000EDFC, l.read32(0xE000EDFC) | 1u << 24);     // DEMCR.TRCENA
    const QString s = t.info().series;
    uint32_t tpiu = 0xE0040000;
    if (s.contains("H7")) {
        l.write32(0x5C001004, l.read32(0x5C001004) | 7u << 20); // DBGMCU: trace and debug clocks
        l.write32(0x5C004FB0, 0xC5ACCE55);
        l.write32(0x5C004000, l.read32(0x5C004000) | 1);        // SWO trace funnel
        tpiu = 0x5C003000;
        l.write32(tpiu + 0xFB0, 0xC5ACCE55);
    } else if (s.contains("H5")) l.write32(0x44024004, (l.read32(0x44024004) & ~0xC0u) | 0x30);
    else if (part == 0xD21) l.write32(0xE0044004, (l.read32(0xE0044004) & ~0xC0u) | 0x30);
    else l.write32(0xE0042004, (l.read32(0xE0042004) & ~0xC0u) | 0x20); // DBGMCU_CR.TRACE_IOEN, asynchronous mode
    if (tpiu == 0xE0040000) l.write32(tpiu + 4, 1);             // 1-bit port
    l.write32(tpiu + 0x10, div - 1);
    l.write32(tpiu + 0xF0, 2);                                  // NRZ (UART)
    if (tpiu == 0xE0040000) l.write32(tpiu + 0x304, 0x100);     // bypass the formatter
    l.write32(0xE0000FB0, 0xC5ACCE55);                          // ITM unlock
    l.write32(0xE0000E80, 0);
    l.write32(0xE0000E40, 0);                                   // unprivileged access allowed
    l.write32(0xE0000E00, ports);
    l.write32(0xE0000E80, 0x00010005);                          // ITM on, trace ID 1, synchronisation packets
    l.write32(0xE0001000, l.read32(0xE0001000) | 1u << 10 | 1); // DWT: sync tap, cycle counter
    return real;
}

void stopSwo(CortexTarget &t) {
    try { t.link().write32(0xE0000E80, 0); } catch (const LinkError &) {}
    t.link().stopSwo();
}

} // namespace ast::stm32
