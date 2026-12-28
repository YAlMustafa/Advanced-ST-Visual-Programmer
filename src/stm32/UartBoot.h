#pragma once
// System bootloader over a serial port (ST application note AN3155).
#include "BootTarget.h"

namespace ast::stm32 {

/// Byte stream to the bootloader; replaced by a model in the tests.
class ByteStream {
public:
    virtual ~ByteStream() = default;
    virtual void open() = 0;
    virtual void close() = 0;
    virtual void write(const QByteArray &d) = 0;
    virtual QByteArray read(int n, int timeoutMs) = 0;  // fewer bytes on timeout
    virtual void discard() = 0;
    virtual void setLines(bool /*dtr*/, bool /*rts*/) {}
};

/// How DTR and RTS are wired to reset the board into its bootloader.
enum class BootLines { None, DtrResetRtsBoot, RtsResetDtrBoot };

std::unique_ptr<ByteStream> openSerial(const QString &port, int baud);

class UartBoot : public BootLink {
public:
    UartBoot(std::unique_ptr<ByteStream> io, QString port, int baud, BootLines lines)
        : m_io(std::move(io)), m_port(std::move(port)), m_baud(baud), m_lines(lines) {}

    void open(OpContext &ctx) override;
    void close() override { m_io->close(); }
    QString description() const override { return QStringLiteral("UART %1 baud").arg(m_baud); }
    ProbeStatus status() const override { return {m_port, QStringLiteral("serial port"), -1}; }
    int version() const override { return m_version; }
    int deviceId() override;
    bool ping() override;
    int maxTransfer() const override { return 256; }
    void read(uint32_t addr, uint8_t *buf, int len) override;
    void write(uint32_t addr, const uint8_t *buf, int len) override;
    void erase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) override;
    void eraseAll(OpContext &ctx) override;
    void go(uint32_t addr) override;
    void readUnprotect(OpContext &ctx) override;

private:
    void lines(bool reset, bool boot);
    void command(int cmd, const char *what);
    void ack(int timeoutMs, const char *what, OpContext *ctx = nullptr);
    void sendChecked(QByteArray d);              // appends the XOR checksum
    std::unique_ptr<ByteStream> m_io;
    QString m_port;
    int m_baud;
    BootLines m_lines;
    int m_version = 0;
    QByteArray m_commands;
};

} // namespace ast::stm32
