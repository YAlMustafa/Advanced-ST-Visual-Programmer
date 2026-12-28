#include "DfuBoot.h"
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>
#include <cstring>

namespace ast::stm32 {

namespace {
enum Request { DNLOAD = 1, UPLOAD = 2, GETSTATUS = 3, CLRSTATUS = 4, ABORT = 6 };
enum State { dfuIDLE = 2, dfuDNLOAD_SYNC = 3, dfuDNBUSY = 4, dfuDNLOAD_IDLE = 5, dfuMANIFEST_SYNC = 6, dfuMANIFEST = 7, dfuUPLOAD_IDLE = 9, dfuERROR = 10 };

class UsbDfuPort : public DfuPort {
public:
    explicit UsbDfuPort(const UsbDeviceInfo &i) : m_info(i) {}
    void open() override {
        QString err;
        // After a reset the device gets a new path: look it up again.
        const auto list = UsbDevice::enumerate(m_info.vid, {m_info.pid});
        if (list.isEmpty()) throw LinkError(QStringLiteral("The USB bootloader is not connected"));
        QString path = list.first().path;
        for (const auto &d : list) if (d.serial == m_info.serial) path = d.path;
        if (!m_usb.open(path, &err))
            throw LinkError(QStringLiteral("The USB bootloader cannot be opened. Its driver must be WinUSB (\"STM32 Bootloader\", part of STM32CubeProgrammer). %1").arg(err));
    }
    void close() override { m_usb.close(); }
    QStringList altNames() override { return m_usb.alternateSettingNames(); }
    void selectAlt(int alt) override { if (!m_usb.selectAlternateSetting(alt)) throw LinkError(QStringLiteral("USB: %1").arg(m_usb.lastError())); }
    int transferSize() override {
        // DFU functional descriptor: length, type 0x21, attributes, detach time (2), transfer size (2)
        const QByteArray c = m_usb.configurationDescriptor();
        for (qsizetype o = 0; o + 1 < c.size() && uint8_t(c[o]) > 1; o += uint8_t(c[o]))
            if (uint8_t(c[o + 1]) == 0x21 && o + 7 <= c.size()) {
                const int n = uint8_t(c[o + 5]) | uint8_t(c[o + 6]) << 8;
                if (n >= 64) return std::min(n, 4096);
            }
        return 1024;
    }
    int request(bool in, int request, int value, uint8_t *data, int len) override {
        const int n = m_usb.control(in ? 0xA1 : 0x21, uint8_t(request), uint16_t(value), 0, data, len);
        if (n < 0) throw LinkError(QStringLiteral("USB: %1").arg(m_usb.lastError()));
        return n;
    }

private:
    UsbDeviceInfo m_info;
    UsbDevice m_usb;
};
} // namespace

std::unique_ptr<DfuPort> openDfuUsb(const UsbDeviceInfo &info) { return std::make_unique<UsbDfuPort>(info); }

QVector<Region> DfuBoot::parseMemoryName(const QString &text) {
    QVector<Region> out;
    if (!text.startsWith('@')) return out;
    const QStringList parts = text.mid(1).split('/');
    const QString name = parts.value(0).trimmed();
    static const QRegularExpression run(QStringLiteral("(\\d+)\\*(\\d+)([ BKM]?)([a-g])"), QRegularExpression::CaseInsensitiveOption);
    for (int i = 1; i + 1 < parts.size(); i += 2) {
        Region r;
        r.name = name;
        r.addr = parseNumber(parts[i]);
        const QString l = name.toLower();
        r.kind = l.contains("option") ? RegionKind::OptionArea : l.contains("otp") ? RegionKind::Otp : l.contains("eeprom") ? RegionKind::Eeprom
                 : l.contains("flash") ? RegionKind::Flash : RegionKind::OptionArea;
        r.name = r.kind == RegionKind::Flash ? QStringLiteral("Embedded Flash") : name;
        uint32_t a = r.addr;
        int idx = 0;
        auto it = run.globalMatch(parts[i + 1]);
        while (it.hasNext()) {
            const auto m = it.next();
            const uint32_t size = m.captured(2).toUInt() * (m.captured(3).toUpper() == "K" ? 1024u : m.captured(3).toUpper() == "M" ? 1048576u : 1u);
            const bool erasable = (m.captured(4).toLower().at(0).unicode() - 'a' + 1) & 2;
            for (uint n = 0; n < m.captured(1).toUInt() && size; ++n) {
                if (erasable && r.kind != RegionKind::OptionArea && r.kind != RegionKind::Otp) r.sectors.push_back({a, size, 1, idx++});
                a += size;
            }
        }
        r.size = a - r.addr;
        r.align = 16;
        if (r.size) out.push_back(r);
    }
    return out;
}

DfuBoot::Status DfuBoot::getStatus() {
    uint8_t b[6] = {};
    if (m_port->request(true, GETSTATUS, 0, b, 6) < 6) throw LinkError(QStringLiteral("The USB bootloader sent an incomplete status"));
    return {b[0], b[1] | b[2] << 8 | b[3] << 16, b[4]};
}

void DfuBoot::idle() {
    for (int i = 0; i < 6; ++i) {
        const Status s = getStatus();
        if (s.state == dfuIDLE) return;
        if (s.state == dfuERROR) m_port->request(false, CLRSTATUS, 0, nullptr, 0);
        else if (s.state == dfuDNBUSY) QThread::msleep(std::clamp(s.pollMs, 1, 1000));
        else m_port->request(false, ABORT, 0, nullptr, 0);
    }
    throw LinkError(QStringLiteral("The USB bootloader is busy"));
}

void DfuBoot::download(int block, const QByteArray &d) {
    QByteArray copy = d;
    m_port->request(false, DNLOAD, block, reinterpret_cast<uint8_t *>(copy.data()), int(copy.size()));
}

void DfuBoot::complete(const char *what, int timeoutMs, OpContext *ctx) {
    QElapsedTimer t;
    t.start();
    for (;;) {
        const Status s = getStatus();
        if (s.state == dfuERROR || s.status) {
            m_port->request(false, CLRSTATUS, 0, nullptr, 0);
            throw LinkError(QStringLiteral("The bootloader reports an error while %1 (%2)").arg(QLatin1String(what),
                            s.status == 3 ? QStringLiteral("memory is protected or cannot be written") : s.status == 8 ? QStringLiteral("address not allowed")
                            : s.status == 11 ? QStringLiteral("read-out protection is active") : QStringLiteral("status %1").arg(s.status)));
        }
        if (s.state != dfuDNBUSY && s.state != dfuDNLOAD_SYNC) return;
        if (t.elapsed() > timeoutMs) throw LinkError(QStringLiteral("The bootloader takes too long (%1)").arg(QLatin1String(what)));
        if (ctx && ctx->cancelled()) throw Cancelled();
        QThread::msleep(std::clamp(s.pollMs, 0, 500));
    }
}

void DfuBoot::setAddress(uint32_t a) {
    for (int i = 0; i < m_regions.size(); ++i) {
        if (!m_regions[i].contains(a) || m_regionAlt[i] == m_alt) continue;
        idle();
        m_port->selectAlt(m_regionAlt[i]);
        m_alt = m_regionAlt[i];
        break;
    }
    QByteArray d(1, 0x21);
    for (int s = 0; s < 32; s += 8) d.append(char(a >> s));
    download(0, d);
    complete("setting the address", 5000);
}

void DfuBoot::open(OpContext &) {
    m_port->open();
    try {
        m_regions.clear();
        m_regionAlt.clear();
        const QStringList names = m_port->altNames();
        for (int i = 0; i < names.size(); ++i)
            for (const Region &r : parseMemoryName(names[i])) { m_regions.push_back(r); m_regionAlt.push_back(i); }
        if (m_regions.isEmpty()) throw LinkError(QStringLiteral("This USB device does not describe any memory"));
        m_alt = 0;
        m_port->selectAlt(0);
        m_size = m_port->transferSize();
        idle();
    } catch (...) { m_port->close(); throw; }
}

bool DfuBoot::ping() {
    try { getStatus(); return true; } catch (const LinkError &) { return false; }
}

void DfuBoot::read(uint32_t addr, uint8_t *buf, int len) {
    idle();
    setAddress(addr);
    idle();
    try {
        const int n = m_port->request(true, UPLOAD, 2, buf, len);
        if (n != len) throw LinkError(QStringLiteral("only %1 of %2 bytes").arg(n).arg(len));
        if (getStatus().state == dfuERROR) throw LinkError(QStringLiteral("read-out protection?"));
    } catch (const LinkError &e) {
        try { idle(); } catch (const LinkError &) {}
        throw LinkError(QStringLiteral("Reading at 0x%1 failed (%2)").arg(addr, 8, 16, QChar('0')).arg(e.message()));
    }
}

void DfuBoot::write(uint32_t addr, const uint8_t *buf, int len) {
    idle();
    setAddress(addr);
    download(2, QByteArray(reinterpret_cast<const char *>(buf), len));
    complete("programming", 10000);
}

void DfuBoot::erase(const QVector<Sector> &sectors, OpContext &ctx, const std::function<void(int)> &done) {
    idle();
    for (int i = 0; i < sectors.size(); ++i) {
        ctx.checkCancel();
        QByteArray d(1, 0x41);
        for (int s = 0; s < 32; s += 8) d.append(char(sectors[i].addr >> s));
        download(0, d);
        complete("erasing", 30000);
        done(i + 1);
    }
}

void DfuBoot::eraseAll(OpContext &ctx) {
    idle();
    download(0, QByteArray(1, 0x41));
    complete("erasing the whole flash", 90000, &ctx);
}

void DfuBoot::go(uint32_t addr) {
    idle();
    setAddress(addr);
    download(0, {});
    try { getStatus(); } catch (const LinkError &) {} // the device leaves the bus
}

void DfuBoot::readUnprotect(OpContext &) {
    idle();
    download(0, QByteArray(1, char(0x92)));
    try { complete("removing the read-out protection", 90000); } catch (const LinkError &) {} // resets when finished
}

} // namespace ast::stm32
