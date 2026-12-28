#pragma once
// System bootloader over USB (DfuSe protocol, ST application notes AN3156 and UM0424).
#include "BootTarget.h"
#include "hw/UsbDevice.h"

namespace ast::stm32 {

/// The control requests of a DFU interface; replaced by a model in the tests.
class DfuPort {
public:
    virtual ~DfuPort() = default;
    virtual void open() = 0;
    virtual void close() = 0;
    virtual QStringList altNames() = 0;
    virtual void selectAlt(int alt) = 0;
    virtual int transferSize() { return 2048; }
    /// Class request to the interface; in = data from the device. Returns the bytes transferred.
    virtual int request(bool in, int request, int value, uint8_t *data, int len) = 0;
};

std::unique_ptr<DfuPort> openDfuUsb(const UsbDeviceInfo &info);

class DfuBoot : public BootLink {
public:
    DfuBoot(std::unique_ptr<DfuPort> port, QString name) : m_port(std::move(port)), m_name(std::move(name)) {}

    void open(OpContext &ctx) override;
    void close() override { m_port->close(); }
    QString description() const override { return QStringLiteral("USB DFU"); }
    ProbeStatus status() const override { return {QStringLiteral("USB bootloader"), m_name, -1}; }
    int version() const override { return m_version; }
    int deviceId() override { return 0; }
    QVector<Region> reportedRegions() const override { return m_regions; }
    bool ping() override;
    int maxTransfer() const override { return m_size; }
    void read(uint32_t addr, uint8_t *buf, int len) override;
    void write(uint32_t addr, const uint8_t *buf, int len) override;
    void erase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) override;
    void eraseAll(OpContext &ctx) override;
    void go(uint32_t addr) override;
    void readUnprotect(OpContext &ctx) override;

    /// "@Internal Flash  /0x08000000/04*016Kg,01*064Kg,07*128Kg"
    static QVector<Region> parseMemoryName(const QString &name);

private:
    struct Status { int status, pollMs, state; };
    Status getStatus();
    void idle();
    void download(int block, const QByteArray &d);
    /// Waits until the last download was carried out.
    void complete(const char *what, int timeoutMs, OpContext *ctx = nullptr);
    void setAddress(uint32_t a);
    std::unique_ptr<DfuPort> m_port;
    QString m_name;
    int m_size = 2048, m_version = 0, m_alt = 0;
    QVector<Region> m_regions;
    QVector<int> m_regionAlt;
};

} // namespace ast::stm32
