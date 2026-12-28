#pragma once
// Serial wire output: set-up of the trace hardware and decoding of the ITM packets.
#include "CortexTarget.h"

namespace ast::stm32 {

/// Turns the raw ITM byte stream into text per stimulus port. Packets may be split anywhere.
class ItmDecoder {
public:
    struct Chunk { int port; QByteArray data; };
    QVector<Chunk> feed(const QByteArray &raw);
    int overflows() const { return m_overflows; }
    void reset() { *this = ItmDecoder(); }

private:
    int m_need = 0, m_port = 0, m_zeros = 0, m_overflows = 0;
    bool m_hw = false, m_continued = false;
    QByteArray m_part;
};

/// Switches on ITM and the SWO pin of the target and the trace input of the probe.
/// Returns the real SWO rate in baud.
int startSwo(CortexTarget &t, int coreHz, int baud, uint32_t ports = 0xFFFFFFFF);
void stopSwo(CortexTarget &t);

} // namespace ast::stm32
