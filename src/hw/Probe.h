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
};

namespace Probes {
/// All connected ST-LINK probes followed by the built-in simulator.
QList<ProbeInfo> enumerate();
std::unique_ptr<SwimLink> open(const ProbeInfo &info, const Device &dev);
}

} // namespace ast
