#pragma once
// Everything a STM32 can be reached through on this computer.
#include "CortexTarget.h"
#include "UartBoot.h"
#include "hw/UsbDevice.h"

namespace ast::stm32 {

struct ConnectionInfo {
    enum Kind { StLink, JLink, Uart, Dfu, Bridge, Simulator };
    Kind kind = Simulator;
    QString id;                 // stable, for remembering the selection
    QString name, detail;
    UsbDeviceInfo usb;
    QString port;               // COM port, or "I2C" / "SPI" / "CAN"
    bool isDebugProbe() const { return kind == StLink || kind == JLink || kind == Simulator; }
};

struct ConnectSettings {
    DebugOptions debug;
    int baud = 115200;
    BootLines lines = BootLines::None;
    QString bridgeParams;       // "add=0x56 br=400"
    int deviceHint = 0;         // for bootloaders that do not report the device
    int simDevice = 0x413;
    bool simRealTime = true;
};

namespace Connections {
QVector<ConnectionInfo> list();
const ConnectionInfo *find(const QVector<ConnectionInfo> &l, const QString &idOrName);
/// For the pictures of the guide: the simulator appears as this probe, and real devices are neither
/// listed nor opened. Every board number is a device of its own; 0: nothing is connected to the probe.
void useStandIn(const QString &name, const QString &firmware);
void setStandInBoard(int number);
std::unique_ptr<Target> open(const ConnectionInfo &info, const ConnectSettings &s);
}

} // namespace ast::stm32
