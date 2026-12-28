#pragma once
// SEGGER J-Link through its own library (JLink_x64.dll), which is loaded from an installed
// "J-Link Software" package or STM32CubeProgrammer. It is not part of this program.
#include "DebugLink.h"
#include <memory>

class QLibrary;

namespace ast::stm32 {

class JLinkDebug : public DebugLink {
public:
    explicit JLinkDebug(quint32 serial);
    ~JLinkDebug() override;
    static QString libraryPath();

    void openProbe(OpContext &ctx) override;
    int enter(DebugPort port, int freqKHz) override;
    void leave() override;
    ProbeStatus status() override;
    void setNrst(bool asserted) override;
    void selectAp(int ap) override;
    uint32_t idcode() override;
    void readMem(uint32_t addr, uint8_t *buf, int len) override;
    void writeMem(uint32_t addr, const uint8_t *buf, int len) override;
    uint16_t read16(uint32_t addr) override;
    void write16(uint32_t addr, uint16_t v) override;

private:
    struct Api;
    void exec(const char *cmd);
    void connectCore();
    std::unique_ptr<Api> m_api;
    quint32 m_serial;
    bool m_open = false, m_core = false;
    int m_ap = 0;
};

} // namespace ast::stm32
