#include "Connections.h"
#include "CliTarget.h"
#include "DfuBoot.h"
#include "JLinkDebug.h"
#include "SimChip.h"
#include "StLinkDebug.h"
#include <QMutex>
#include <QSerialPortInfo>

namespace ast::stm32::Connections {

namespace {
QString shortSerial(const QString &s) { return s.size() > 16 ? s.left(6) + QStringLiteral("…") + s.right(6) : s; }

/// The simulated chips keep their contents while the program runs.
std::shared_ptr<SimChip> simChip(int id) {
    static QHash<int, std::shared_ptr<SimChip>> chips;
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    auto &c = chips[id];
    if (!c) c = std::make_shared<SimChip>(*Database::instance().load(id), id == 0x413 ? 1024 : 128, SimChip::modelFor(id));
    return c;
}
} // namespace

QVector<ConnectionInfo> list() {
    QVector<ConnectionInfo> out;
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
