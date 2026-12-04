#include "Probe.h"
#include "Simulator.h"
#include "StLink.h"

namespace ast::Probes {

QList<ProbeInfo> enumerate() {
    QList<ProbeInfo> out;
    for (const auto &u : UsbDevice::enumerate(0x0483, StLinkSwim::supportedPids())) {
        ProbeInfo p;
        p.kind = ProbeInfo::StLink;
        p.usb = u;
        p.name = StLinkSwim::modelName(u.pid);
        QString serial = u.serial;
        if (serial.size() > 16) serial = serial.left(6) + QStringLiteral("…") + serial.right(6);
        p.detail = QStringLiteral("USB %1").arg(serial);
        p.id = QStringLiteral("stlink:%1").arg(u.serial.toLower());
        out << p;
    }
    ProbeInfo sim;
    sim.kind = ProbeInfo::Simulator;
    sim.id = QStringLiteral("sim");
    sim.name = QStringLiteral("Simulator");
    sim.detail = QStringLiteral("Virtual STM8 target — no hardware needed");
    out << sim;
    return out;
}

std::unique_ptr<SwimLink> open(const ProbeInfo &info, const Device &dev) {
    if (info.kind == ProbeInfo::Simulator) return std::make_unique<SimulatedLink>(dev);
    return std::make_unique<StLinkSwim>(info.usb);
}

} // namespace ast::Probes
