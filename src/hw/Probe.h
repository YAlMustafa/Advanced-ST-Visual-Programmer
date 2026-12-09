#pragma once
#include "SwimLink.h"
#include "UsbDevice.h"
#include "core/Device.h"
#include <QList>
#include <memory>

namespace ast {

struct ProbeInfo {
    enum Kind { StLink, Simulator } kind = Simulator;
    QString id;       // stable key
    QString name;     // "ST-LINK/V2"
    QString detail;   // serial / description
    UsbDeviceInfo usb;
    bool standIn = false; // shown as an ST-LINK but served by the simulator (documentation screenshots)
};

namespace Probes {
/// All connected ST-LINK probes followed by the built-in simulator.
QList<ProbeInfo> enumerate();
std::unique_ptr<SwimLink> open(const ProbeInfo &info, const Device &dev);
/// For the guide screenshot tool only: list a single ST-LINK with this name and firmware,
/// backed by the simulator. Real USB probes are then not enumerated or opened at all.
void useStandIn(const QString &name, const QString &firmware);
}

} // namespace ast
