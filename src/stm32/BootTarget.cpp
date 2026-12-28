#include "BootTarget.h"
#include <QThread>
#include <algorithm>

namespace ast::stm32 {

BootTarget::~BootTarget() { try { m_link->close(); } catch (...) {} }

void BootTarget::connect(OpContext &ctx) {
    m_link->open(ctx);
    m_info.probe = m_link->status();
    m_info.connection = m_link->description();
    m_info.bootloaderVersion = m_link->version();
    int id = m_link->deviceId();
    Database &db = Database::instance();
    if (!id) {
        // USB does not report the ID. Some bootloaders allow reading the debug ID register.
        for (uint32_t a : {0xE0042000u, 0x40015800u, 0xE0044000u, 0x44024000u, 0x5C001000u}) {
            try {
                const int v = int(readWord(a) & 0xFFF);
                if (v && v != 0xFFF && db.find(v)) { id = v; break; }
            } catch (const LinkError &) {}
        }
    }
    if (!id) id = m_hint;
    const QVector<Region> reported = m_link->reportedRegions();
    m_connected = true;
    if (id && db.find(id)) {
        identify(id, 0, ctx);
        if (const Region *own = [&]() -> const Region * { for (const Region &r : reported) if (r.kind == RegionKind::Flash) return &r; return nullptr; }()) {
            // The device knows its own flash size best.
            for (Region &r : m_regions) if (r.kind == RegionKind::Flash) { r.size = own->size; r.sectors = own->sectors; m_info.flashKb = int(own->size / 1024); }
        }
    } else if (!reported.isEmpty()) {
        m_def = std::make_shared<DeviceDef>();
        m_regions = reported;
        m_info.deviceId = 0;
        m_info.name = QStringLiteral("STM32");
        for (const Region &r : reported) if (r.kind == RegionKind::Flash) { m_info.flashKb = int(r.size / 1024); break; }
        ctx.log(LogLevel::Info, QStringLiteral("The bootloader does not tell the exact device. Programming works; choose the device in the connection settings to edit option bytes."));
    } else {
        m_link->close();
        m_connected = false;
        throw LinkError(id ? QStringLiteral("Unknown device ID 0x%1").arg(id, 3, 16, QChar('0')) : QStringLiteral("The bootloader does not tell the device. Choose it in the connection settings."));
    }
    // Protected devices answer, but refuse to read their memory.
    if (!m_info.rdpLevel) {
        for (const Region &r : std::as_const(m_regions)) {
            if (r.kind != RegionKind::Flash) continue;
            try { readWord(r.addr); } catch (const LinkError &) { m_info.rdpLevel = 1; }
            break;
        }
    }
    ctx.log(LogLevel::Success, QStringLiteral("%1%2, bootloader version %3.%4, %5 KB flash").arg(m_info.name,
            id ? QStringLiteral(" (ID 0x%1)").arg(id, 3, 16, QChar('0')) : QString()).arg(m_info.bootloaderVersion >> 4).arg(m_info.bootloaderVersion & 15).arg(m_info.flashKb));
    if (m_info.rdpLevel) ctx.log(LogLevel::Warning, QStringLiteral("The device is read-out protected"));
}

void BootTarget::disconnect(bool run) {
    if (m_connected && run) { try { SilentContext c; this->run(c); } catch (const LinkError &) {} }
    m_connected = false;
    m_link->close();
}

void BootTarget::readRaw(uint32_t addr, uint8_t *buf, int len) {
    const int max = m_link->maxTransfer();
    while (len > 0) {
        const int n = std::min(len, max);
        m_link->read(addr, buf, n);
        addr += uint32_t(n); buf += n; len -= n;
    }
}

bool BootTarget::canEraseChip() const { return !m_info.series.contains("L0") && !m_info.series.contains("L1"); }

void BootTarget::doWrite(const Region &r, uint32_t addr, const QByteArray &data, OpContext &ctx, const std::function<void(qint64)> &done) {
    const int al = std::max(4, r.align);
    const int block = std::max(al, m_link->maxTransfer() / al * al);
    for (qsizetype o = 0; o < data.size();) {
        ctx.checkCancel();
        QByteArray b = data.mid(o, block);
        const qsizetype n = b.size();
        while (b.size() % al) b.append(char(r.erased));
        m_link->write(addr + uint32_t(o), reinterpret_cast<const uint8_t *>(b.constData()), int(b.size()));
        o += n;
        done(o);
    }
}

void BootTarget::writeRam(uint32_t addr, const QByteArray &data, OpContext &ctx) {
    Region r;
    r.align = 4;
    r.erased = 0;
    doWrite(r, addr, data, ctx, [&](qint64 n) { ctx.progress(n, data.size(), QStringLiteral("Writing RAM")); });
}

QVector<OptionItem> BootTarget::readOptions(OpContext &ctx) {
    if (!m_info.deviceId) throw LinkError(QStringLiteral("Choose the device in the connection settings to work with option bytes"));
    return Target::readOptions(ctx);
}

void BootTarget::reconnect(OpContext &ctx) {
    QString err;
    for (int i = 0; i < 20; ++i) {
        ctx.checkCancel();
        m_link->close();
        QThread::msleep(i ? 500 : 200);
        try { m_link->open(ctx); return; } catch (const LinkError &e) { err = e.message(); }
    }
    throw LinkError(QStringLiteral("The bootloader did not start again (%1). Reset the board with BOOT0 active and connect again.").arg(err));
}

void BootTarget::doWriteOption(uint32_t bank, const QByteArray &data, OpContext &) {
    // Writing to the option area makes the bootloader erase, program and reload it.
    for (int o = 0; o < data.size(); o += m_link->maxTransfer()) {
        const QByteArray b = data.mid(o, m_link->maxTransfer());
        m_link->write(bank + uint32_t(o), reinterpret_cast<const uint8_t *>(b.constData()), int(b.size()));
    }
}

void BootTarget::afterOptions(OpContext &ctx) { reconnect(ctx); }

void BootTarget::removeProtection(OpContext &ctx) {
    ctx.log(LogLevel::Info, QStringLiteral("Removing the read-out protection. The device erases its flash; this can take up to a minute."));
    m_link->readUnprotect(ctx);
    reconnect(ctx);
    m_info.rdpLevel = 0;
    if (onInfo) onInfo(m_info);
    ctx.log(LogLevel::Success, QStringLiteral("Read-out protection removed, the flash is empty"));
}

void BootTarget::run(OpContext &ctx) {
    uint32_t start = 0x08000000;
    for (const Region &r : std::as_const(m_regions)) if (r.kind == RegionKind::Flash) { start = r.addr; break; }
    m_link->go(start);
    m_connected = false;
    m_link->close();
    ctx.log(LogLevel::Info, QStringLiteral("Firmware started. Reset the board with BOOT0 active to reach the bootloader again."));
}

} // namespace ast::stm32
