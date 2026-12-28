#pragma once
// ST-LINK/V2, V2-1 and V3 as SWD/JTAG debug probe (native USB protocol, no ST software needed).
#include "DebugLink.h"
#include "hw/StLink.h" // StLinkVersion, model names
#include <QSet>

namespace ast::stm32 {

class StLinkDebug : public DebugLink {
public:
    explicit StLinkDebug(const UsbDeviceInfo &info) : m_info(info) {}
    ~StLinkDebug() override;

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
    uint32_t readCoreReg(int reg) override;
    void writeCoreReg(int reg, uint32_t v) override;
    uint32_t read32(uint32_t addr) override;
    void write32(uint32_t addr, uint32_t v) override;

    bool supportsSwo() const override { return m_ver.stlink >= 3 || m_ver.jtag >= 13; }
    void startSwo(int baud) override;
    void stopSwo() override;
    QByteArray readSwo() override;

private:
    QByteArray command(std::initializer_list<int> head, const QByteArray &args, int rxLen, int timeoutMs = 2000);
    void send(const uint8_t *data, int len);
    /// Command with a status byte in front of the answer; repeats when the target asks to wait.
    QByteArray checked(std::initializer_list<int> head, const QByteArray &args, int rxLen);
    bool block(bool write, int width, uint32_t addr, uint8_t *rd, const uint8_t *wr, int len);
    void transfer(bool write, int width, uint32_t addr, uint8_t *rd, const uint8_t *wr, int len);
    int maxBlock();
    int setFrequency(DebugPort port, int kHz);
    void leaveCurrentMode();

    UsbDeviceInfo m_info;
    UsbDevice m_usb;
    StLinkVersion m_ver;
    double m_volts = -1;
    bool m_noVoltage = false, m_active = false, m_nrst = false, m_swo = false;
    int m_ap = 0, m_block = 0;
    QSet<int> m_openAps;
};

} // namespace ast::stm32
