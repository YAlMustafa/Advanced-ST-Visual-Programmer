#include "DebugLink.h"

namespace ast::stm32 {

namespace {
constexpr uint32_t DHCSR = 0xE000EDF0, DCRSR = 0xE000EDF4, DCRDR = 0xE000EDF8;
void waitRegReady(DebugLink &l) {
    for (int i = 0; i < 100; ++i)
        if (l.read32(DHCSR) & (1u << 16)) return;
    throw LinkError(QStringLiteral("Core register access timed out (is the core halted?)"));
}
} // namespace

uint32_t DebugLink::readCoreReg(int reg) {
    write32(DCRSR, uint32_t(reg));
    waitRegReady(*this);
    return read32(DCRDR);
}

void DebugLink::writeCoreReg(int reg, uint32_t v) {
    write32(DCRDR, v);
    write32(DCRSR, uint32_t(reg) | (1u << 16));
    waitRegReady(*this);
}

} // namespace ast::stm32
