#pragma once
// I2C, SPI and CAN bootloader connections. They need the bridge of an STLINK-V3 and ST's own
// STM32_Programmer_CLI; this class runs that tool in the background, one call per step.
#include "Target.h"

namespace ast::stm32 {

class CliTarget : public Target {
public:
    /// port: "I2C", "SPI" or "CAN"; params: extra connection parameters such as "add=0x56"
    CliTarget(QString port, QStringList params) : m_port(std::move(port)), m_params(std::move(params)) {}
    static QString toolPath();   // empty when STM32CubeProgrammer is not installed

    void connect(OpContext &ctx) override;
    void disconnect(bool run) override;
    bool alive() override { return m_connected; }
    void writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) override;
    void writeOptions(const OptionChanges &changes, OpContext &ctx) override;
    void removeProtection(OpContext &ctx) override;
    void run(OpContext &ctx) override;

protected:
    void readRaw(uint32_t addr, uint8_t *buf, int len) override;
    int readChunk() const override { return 65536; }
    void doErase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) override;
    void doEraseChip(OpContext &ctx) override;
    void doWrite(const Region &r, uint32_t addr, const QByteArray &data, OpContext &ctx, const std::function<void(qint64)> &done) override;
    void doWriteOption(uint32_t, const QByteArray &, OpContext &) override {}
    void afterOptions(OpContext &) override {}
    QString dbInterface() const override { return QStringLiteral("Bootloader"); }

private:
    QString call(const QStringList &args, OpContext *ctx, int timeoutMs = 120000);
    QString m_port;
    QStringList m_params;
    bool m_connected = false;
};

} // namespace ast::stm32
