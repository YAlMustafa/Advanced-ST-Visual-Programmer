#pragma once
#include "SwimLink.h"
#include "UsbDevice.h"
#include <QByteArray>

namespace ast {

struct StLinkVersion {
    int stlink = 0, jtag = 0, swim = 0;
    uint16_t vid = 0, pid = 0;
    QString text() const;
};

/// Native ST-LINK/V2, V2-1 and V3 driver speaking the ST-LINK USB protocol directly
/// (SWIM mode only — the STM8 debug/programming interface). No ST software required.
class StLinkSwim : public SwimLink {
public:
    explicit StLinkSwim(const UsbDeviceInfo &info);
    ~StLinkSwim() override;

    static QList<uint16_t> supportedPids();
    static QString modelName(uint16_t pid);

    /// Open the USB device and read version / voltage without touching the target.
    void openProbe();
    StLinkVersion version() const { return m_ver; }
    double readTargetVoltage();

    void connect(bool highSpeed, OpContext &ctx) override;
    void disconnect(bool runTarget) override;
    void readMem(uint32_t addr, uint8_t *buf, int len) override;
    void writeMem(uint32_t addr, const uint8_t *buf, int len) override;
    ProbeStatus status() override;
    bool detectTarget() override;
    int maxChunk() const override { return 1024; }

private:
    QByteArray command(const QByteArray &cmd, int rxLen, int timeoutMs = 2000);
    void send(const uint8_t *data, int len);
    void swim(uint8_t sub, const QByteArray &args = {}, bool waitStatus = true);
    void waitSwimStatus(int timeoutMs = 1000);
    void leaveCurrentMode();
    void enterSwim(bool highSpeed); // SWIM activation under reset, CPU stalled
    void writeByte(uint32_t addr, uint8_t v);

    UsbDeviceInfo m_info;
    UsbDevice m_usb;
    StLinkVersion m_ver;
    bool m_noVoltage = false; // probe stalls GET_TARGET_VOLTAGE (some clones)
    bool m_inSwim = false;
};

} // namespace ast
