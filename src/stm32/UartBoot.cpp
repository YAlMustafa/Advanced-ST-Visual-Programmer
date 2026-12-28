#include "UartBoot.h"
#include <QElapsedTimer>
#include <QSerialPort>
#include <QThread>
#include <algorithm>

namespace ast::stm32 {

namespace {
constexpr char ACK = 0x79, NACK = 0x1F;

class SerialStream : public ByteStream {
public:
    SerialStream(const QString &port, int baud) : m_name(port), m_baud(baud) {}
    void open() override {
        close();
        // Created here because it must live in the thread that uses it.
        m_port = std::make_unique<QSerialPort>(m_name);
        m_port->setBaudRate(m_baud);
        m_port->setDataBits(QSerialPort::Data8);
        m_port->setParity(QSerialPort::EvenParity);
        m_port->setStopBits(QSerialPort::OneStop);
        m_port->setFlowControl(QSerialPort::NoFlowControl);
        if (!m_port->open(QIODevice::ReadWrite)) {
            const QString e = m_port->error() == QSerialPort::PermissionError ? QStringLiteral("it is used by another program") : m_port->errorString();
            m_port.reset();
            throw LinkError(QStringLiteral("Cannot open %1: %2").arg(m_name, e));
        }
    }
    void close() override { m_port.reset(); }
    void write(const QByteArray &d) override {
        need();
        m_port->write(d);
        while (m_port->bytesToWrite() > 0)
            if (!m_port->waitForBytesWritten(3000)) throw LinkError(QStringLiteral("Writing to %1 failed: %2").arg(m_name, m_port->errorString()));
    }
    QByteArray read(int n, int timeoutMs) override {
        need();
        QByteArray out;
        QElapsedTimer t;
        t.start();
        while (out.size() < n) {
            if (m_port->bytesAvailable() == 0) {
                const int left = timeoutMs - int(t.elapsed());
                if (left <= 0) break;
                if (!m_port->waitForReadyRead(left) && m_port->error() == QSerialPort::ResourceError)
                    throw LinkError(QStringLiteral("%1 was disconnected").arg(m_name));
            }
            out += m_port->read(n - out.size());
        }
        return out;
    }
    void discard() override { need(); m_port->clear(QSerialPort::Input); m_port->readAll(); }
    void setLines(bool dtr, bool rts) override { need(); m_port->setDataTerminalReady(dtr); m_port->setRequestToSend(rts); }

private:
    void need() const { if (!m_port) throw LinkError(QStringLiteral("%1 is not open").arg(m_name)); }
    QString m_name;
    int m_baud;
    std::unique_ptr<QSerialPort> m_port;
};

QByteArray address(uint32_t a) {
    QByteArray b;
    for (int s = 24; s >= 0; s -= 8) b.append(char(a >> s));
    return b;
}
} // namespace

std::unique_ptr<ByteStream> openSerial(const QString &port, int baud) { return std::make_unique<SerialStream>(port, baud); }

void UartBoot::lines(bool reset, bool boot) {
    if (m_lines == BootLines::None) return;
    const bool dtr = m_lines == BootLines::DtrResetRtsBoot ? reset : boot;
    const bool rts = m_lines == BootLines::DtrResetRtsBoot ? boot : reset;
    m_io->setLines(dtr, rts);
}

void UartBoot::ack(int timeoutMs, const char *what, OpContext *ctx) {
    QElapsedTimer t;
    t.start();
    do {
        const QByteArray r = m_io->read(1, std::min(timeoutMs, 250));
        if (ctx && ctx->cancelled()) throw Cancelled();
        if (r.isEmpty()) continue;
        if (r[0] == ACK) return;
        if (r[0] == NACK) throw LinkError(QStringLiteral("The bootloader refused: %1").arg(QLatin1String(what)));
        throw LinkError(QStringLiteral("Unexpected answer 0x%1 from the bootloader (%2)").arg(uint8_t(r[0]), 2, 16, QChar('0')).arg(QLatin1String(what)));
    } while (t.elapsed() < timeoutMs);
    throw LinkError(QStringLiteral("The bootloader does not answer (%1)").arg(QLatin1String(what)));
}

void UartBoot::command(int cmd, const char *what) {
    m_io->write(QByteArray(1, char(cmd)) + char(~cmd));
    ack(1000, what);
}

void UartBoot::sendChecked(QByteArray d) {
    char x = 0;
    for (char c : std::as_const(d)) x ^= c;
    m_io->write(d + x);
}

void UartBoot::open(OpContext &ctx) {
    m_io->open();
    try {
        lines(false, true);
        if (m_lines != BootLines::None) {
            QThread::msleep(20);
            lines(true, true);
            QThread::msleep(50);
            lines(false, true);
            QThread::msleep(100);
        }
        bool ok = false;
        for (int i = 0; i < 4 && !ok; ++i) {
            ctx.checkCancel();
            m_io->discard();
            m_io->write(QByteArray(1, 0x7F));
            const QByteArray r = m_io->read(1, 500);
            // A bootloader that already knows the baud rate takes 0x7F as half of a command and answers
            // NACK after the second byte.
            ok = !r.isEmpty() && (r[0] == ACK || r[0] == NACK);
        }
        if (!ok) throw LinkError(QStringLiteral("No bootloader answers on %1. Set BOOT0 high and reset the board, and check that TX and RX are crossed.").arg(m_port));
        m_io->discard();
        command(0x00, "get commands");
        const QByteArray n = m_io->read(1, 1000);
        if (n.isEmpty()) throw LinkError(QStringLiteral("The bootloader sent an incomplete answer"));
        const QByteArray l = m_io->read(uint8_t(n[0]) + 1, 1000);
        ack(1000, "get commands");
        m_version = l.isEmpty() ? 0 : uint8_t(l[0]);
        m_commands = l.mid(1);
    } catch (...) {
        m_io->close();
        throw;
    }
}

int UartBoot::deviceId() {
    command(0x02, "get ID");
    const QByteArray n = m_io->read(1, 1000);
    const QByteArray id = n.isEmpty() ? QByteArray() : m_io->read(uint8_t(n[0]) + 1, 1000);
    ack(1000, "get ID");
    return id.size() >= 2 ? (uint8_t(id[0]) << 8 | uint8_t(id[1])) & 0xFFF : 0;
}

bool UartBoot::ping() {
    try { return deviceId() != 0; } catch (const LinkError &) { return false; }
}

void UartBoot::read(uint32_t addr, uint8_t *buf, int len) {
    // The refusal here means read-out protection, later ones a forbidden address.
    command(0x11, "reading memory (read-out protection?)");
    sendChecked(address(addr));
    ack(1000, "reading this address");
    m_io->write(QByteArray(1, char(len - 1)) + char(~(len - 1)));
    ack(1000, "reading memory");
    const QByteArray d = m_io->read(len, 1000 + len * 12000 / m_baud);
    if (d.size() != len) throw LinkError(QStringLiteral("The bootloader sent only %1 of %2 bytes").arg(d.size()).arg(len));
    memcpy(buf, d.constData(), size_t(len));
}

void UartBoot::write(uint32_t addr, const uint8_t *buf, int len) {
    command(0x31, "writing memory (read-out protection?)");
    sendChecked(address(addr));
    ack(1000, "writing to this address");
    QByteArray d(1, char(len - 1));
    d.append(reinterpret_cast<const char *>(buf), len);
    sendChecked(d);
    ack(3000 + len * 12000 / m_baud, "writing memory");
}

void UartBoot::erase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) {
    const bool ext = m_commands.contains(0x44);
    if (!ext && !m_commands.contains(0x43)) throw LinkError(QStringLiteral("This bootloader has no erase command"));
    // Small groups keep the progress moving; the time limit covers the slowest 128 KB sectors.
    for (int i = 0; i < sectors.size();) {
        ctx.checkCancel();
        int n = 1;
        uint32_t bytes = sectors[i].size;
        while (i + n < sectors.size() && n < 32 && bytes + sectors[i + n].size <= 65536) bytes += sectors[i + n++].size;
        QByteArray d;
        if (ext) {
            command(0x44, "erasing (read-out protection?)");
            d.append(char((n - 1) >> 8)).append(char(n - 1));
            for (int k = 0; k < n; ++k) d.append(char(sectors[i + k].index >> 8)).append(char(sectors[i + k].index));
        } else {
            command(0x43, "erasing (read-out protection?)");
            d.append(char(n - 1));
            for (int k = 0; k < n; ++k) {
                if (sectors[i + k].index > 255) throw LinkError(QStringLiteral("This bootloader cannot erase page %1").arg(sectors[i + k].index));
                d.append(char(sectors[i + k].index));
            }
        }
        sendChecked(d);
        ack(8000 + n * 1000, "erasing (write protection?)");
        i += n;
        done(i);
    }
}

void UartBoot::eraseAll(OpContext &ctx) {
    if (m_commands.contains(0x44)) {
        command(0x44, "erasing (read-out protection?)");
        m_io->write(QByteArray::fromHex("ffff00"));
    } else {
        command(0x43, "erasing (read-out protection?)");
        m_io->write(QByteArray::fromHex("ff00"));
    }
    ack(90000, "erasing the whole flash", &ctx);
}

void UartBoot::go(uint32_t addr) {
    lines(false, false);
    command(0x21, "starting the firmware");
    sendChecked(address(addr));
    ack(1000, "starting the firmware");
}

void UartBoot::readUnprotect(OpContext &ctx) {
    command(0x92, "removing the read-out protection");
    ack(90000, "removing the read-out protection", &ctx);
}

} // namespace ast::stm32
