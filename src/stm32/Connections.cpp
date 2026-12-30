#include "Connections.h"
#include "CliTarget.h"
#include "DfuBoot.h"
#include "JLinkDebug.h"
#include "SimChip.h"
#include "StLinkDebug.h"
#include <QElapsedTimer>
#include <QMutex>
#include <QSerialPortInfo>
#include <atomic>

namespace ast::stm32::Connections {

namespace {
QString shortSerial(const QString &s) { return s.size() > 16 ? s.left(6) + QStringLiteral("…") + s.right(6) : s; }

/// The simulated chips keep their contents while the program runs.
/// Every simulated device exists once. The boards of the stand-in are different chips of the same type.
std::shared_ptr<SimChip> simChip(int id, int board = 0) {
    static QHash<int, std::shared_ptr<SimChip>> chips;
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    auto &c = chips[id + board * 0x10000];
    if (!c) c = std::make_shared<SimChip>(*Database::instance().load(id), id == 0x413 ? 1024 : 128, SimChip::modelFor(id));
    return c;
}

QString g_standInName, g_standInFirmware;
std::atomic_int g_standInBoard{1};

class StandInLink : public SimLink {
public:
    using SimLink::SimLink;
    ProbeStatus status() override { return {g_standInName, g_standInFirmware, 3.29}; }
    int enter(DebugPort port, int freqKHz) override { check(); return SimLink::enter(port, freqKHz); }
    void readMem(uint32_t addr, uint8_t *buf, int len) override {
        check();
        SimLink::readMem(addr, buf, len);
        constexpr uint32_t uid = 0x1FFF7A10; // STM32F4
        if (uid >= addr && uid < addr + uint32_t(len)) buf[uid - addr] = uint8_t(buf[uid - addr] + g_standInBoard);
    }
    void writeMem(uint32_t addr, const uint8_t *buf, int len) override { check(); SimLink::writeMem(addr, buf, len); }
    bool supportsSwo() const override { return true; }
    void startSwo(int) override { m_line = 0; m_next.start(); }
    QByteArray readSwo() override {
        if (m_next.elapsed() < 150 * m_line) return {};
        QByteArray itm; // software source packets of port 0, one byte each
        const QString text = m_line == 0 ? QStringLiteral("MyProduct 2.1.0 started\n") : QStringLiteral("temperature %1.%2 C, fan %3 %\n").arg(23 + m_line / 6).arg(m_line * 7 % 10).arg(40 + m_line);
        for (char c : text.toLatin1()) itm.append(char(0x01)).append(c);
        ++m_line;
        return itm;
    }

private:
    void check() const { if (!g_standInBoard) throw LinkError(QStringLiteral("no target answers")); }
    QElapsedTimer m_next;
    int m_line = 0;
};
} // namespace

void useStandIn(const QString &name, const QString &firmware) {
    g_standInName = name;
    g_standInFirmware = firmware;
}
void setStandInBoard(int number) { g_standInBoard = number; }

QVector<ConnectionInfo> list() {
    QVector<ConnectionInfo> out;
    if (!g_standInName.isEmpty()) {
        ConnectionInfo probe, uart, sim;
        probe.kind = ConnectionInfo::StLink;
        probe.id = QStringLiteral("stlink:guide");
        probe.name = g_standInName;
        uart.kind = ConnectionInfo::Uart;
        uart.id = QStringLiteral("uart:com5");
        uart.name = QStringLiteral("UART COM5");
        uart.port = QStringLiteral("COM5");
        uart.detail = QStringLiteral("USB Serial Port");
        sim.id = QStringLiteral("sim");
        sim.name = QStringLiteral("Simulator");
        return {probe, uart, sim};
    }
    for (const auto &u : UsbDevice::enumerate(0x0483, StLinkSwim::supportedPids())) {
        ConnectionInfo c;
        c.kind = ConnectionInfo::StLink;
        c.usb = u;
        c.name = StLinkSwim::modelName(u.pid);
        c.detail = QStringLiteral("USB %1").arg(shortSerial(u.serial));
        c.id = QStringLiteral("stlink:%1").arg(u.serial.toLower());
        out << c;
    }
    for (const auto &u : UsbDevice::enumerate(0x1366, {})) {
        ConnectionInfo c;
        c.kind = ConnectionInfo::JLink;
        c.usb = u;
        c.name = QStringLiteral("J-Link");
        c.detail = QStringLiteral("USB %1").arg(shortSerial(u.serial));
        c.id = QStringLiteral("jlink:%1").arg(u.serial.toLower());
        out << c;
    }
    for (const auto &u : UsbDevice::enumerate(0x0483, {0xDF11})) {
        ConnectionInfo c;
        c.kind = ConnectionInfo::Dfu;
        c.usb = u;
        c.name = QStringLiteral("USB bootloader");
        c.detail = QStringLiteral("DFU %1").arg(shortSerial(u.serial));
        c.id = QStringLiteral("dfu:%1").arg(u.serial.toLower());
        out << c;
    }
    for (const QSerialPortInfo &p : QSerialPortInfo::availablePorts()) {
        ConnectionInfo c;
        c.kind = ConnectionInfo::Uart;
        c.port = p.portName();
        c.name = QStringLiteral("UART %1").arg(p.portName());
        c.detail = p.description();
        c.id = QStringLiteral("uart:%1").arg(p.portName().toLower());
        out << c;
    }
    if (!CliTarget::toolPath().isEmpty()) {
        for (const char *b : {"I2C", "SPI", "CAN"}) {
            ConnectionInfo c;
            c.kind = ConnectionInfo::Bridge;
            c.port = QString::fromLatin1(b);
            c.name = QStringLiteral("%1 bootloader").arg(c.port);
            c.detail = QStringLiteral("STLINK-V3 bridge");
            c.id = QStringLiteral("bridge:%1").arg(c.port.toLower());
            out << c;
        }
    }
    ConnectionInfo sim;
    sim.id = QStringLiteral("sim");
    sim.name = QStringLiteral("Simulator");
    sim.detail = QStringLiteral("Virtual STM32, no hardware needed");
    out << sim;
    return out;
}

const ConnectionInfo *find(const QVector<ConnectionInfo> &l, const QString &key) {
    for (const ConnectionInfo &c : l) if (c.id.compare(key, Qt::CaseInsensitive) == 0) return &c;
    for (const ConnectionInfo &c : l) // "stlink", "COM5", "i2c", or part of a serial number
        if (c.id.startsWith(key + ':', Qt::CaseInsensitive) || c.port.compare(key, Qt::CaseInsensitive) == 0 ||
            (key.size() >= 4 && c.usb.serial.contains(key, Qt::CaseInsensitive))) return &c;
    return nullptr;
}

std::unique_ptr<Target> open(const ConnectionInfo &info, const ConnectSettings &s) {
    if (!g_standInName.isEmpty()) return std::make_unique<CortexTarget>(std::make_unique<StandInLink>(simChip(s.simDevice, g_standInBoard), s.simRealTime), s.debug);
    switch (info.kind) {
    case ConnectionInfo::StLink: return std::make_unique<CortexTarget>(std::make_unique<StLinkDebug>(info.usb), s.debug);
    case ConnectionInfo::JLink: return std::make_unique<CortexTarget>(std::make_unique<JLinkDebug>(info.usb.serial.toUInt()), s.debug);
    case ConnectionInfo::Uart: return std::make_unique<BootTarget>(std::make_unique<UartBoot>(openSerial(info.port, s.baud), info.port, s.baud, s.lines), s.deviceHint);
    case ConnectionInfo::Dfu: return std::make_unique<BootTarget>(std::make_unique<DfuBoot>(openDfuUsb(info.usb), shortSerial(info.usb.serial)), s.deviceHint);
    case ConnectionInfo::Bridge: return std::make_unique<CliTarget>(info.port, s.bridgeParams.split(' ', Qt::SkipEmptyParts));
    case ConnectionInfo::Simulator: break;
    }
    return std::make_unique<CortexTarget>(std::make_unique<SimLink>(simChip(s.simDevice), s.simRealTime), s.debug);
}

} // namespace ast::stm32::Connections
