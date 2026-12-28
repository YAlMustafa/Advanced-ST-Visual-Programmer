#include "Target.h"
#include <QElapsedTimer>
#include <QThread>
#include <QtEndian>
#include <algorithm>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#endif

namespace ast::stm32 {

namespace {
QString hex(uint32_t v, int w = 8) { return QStringLiteral("0x%1").arg(v, w, 16, QChar('0')).toUpper().replace("0X", "0x"); }
QString kb(qint64 b) { return b >= 10240 || b % 1024 == 0 ? QStringLiteral("%1 KB").arg(b / 1024) : QStringLiteral("%1 bytes").arg(b); }

uint32_t uidAddress(int id, const QString &series) {
    const QString s = series.toUpper();
    if (id == 0x452) return 0x1FF07A10;
    if (s.contains("F0") || s.contains("F3")) return 0x1FFFF7AC;
    if (s.contains("F1")) return 0x1FFFF7E8;
    if (s.contains("F2") || s.contains("F4")) return 0x1FFF7A10;
    if (s.contains("F7")) return 0x1FF0F420;
    if (s.contains("L4") || s.contains("G0") || s.contains("G4") || s == "STM32WB" || s == "STM32WL") return 0x1FFF7590;
    if (s.contains("L5")) return 0x0BFA0590;
    if (s.contains("U5")) return 0x0BFA0700;
    if (id == 0x450 || id == 0x483) return 0x1FF1E800;
    if (id == 0x480 || id == 0x484 || id == 0x474) return 0x08FFF800;
    return 0;
}
} // namespace

Hash hashOf(const uint8_t *p, qint64 len) {
    Hash h;
    for (qint64 i = 0; i + 4 <= len; i += 4) {
        const uint32_t w = qFromLittleEndian<quint32>(p + i);
        h.a += w;
        h.b += h.a;
        const uint32_t x = h.x ^ w;
        h.x = (x >> 13) | (x << 19);
    }
    return h;
}

QString irreversibleReason(const QString &name, uint32_t v) {
    if (name == "RDP" && v == 0xCC)
        return QStringLiteral("Read-out protection level 2 is permanent. The debug port and the bootloader are disabled forever.");
    if (name == "PRODUCT_STATE" && (v == 0x5C || v == 0x72 || v == 0xC6 || v == 0x2E))
        return QStringLiteral("This product state closes the device. It can only be opened again with debug authentication, or not at all (Locked).");
    if (name == "RDP_level" && v == 0x72)
        return QStringLiteral("Read-out protection level 2 is permanent.");
    if (name == "NVSTATE" && v == 0x51)
        return QStringLiteral("Closing the device is only reversible with debug authentication.");
    if (name == "BOOT_LOCK" && v)
        return QStringLiteral("With BOOT_LOCK the device always starts from flash. Together with read-out protection the debug port is lost forever.");
    return {};
}

// ------------------------------------------------------------------------------------- identification

const Region *Target::regionAt(uint32_t a) const {
    for (const Region &r : m_regions) if (r.contains(a)) return &r;
    return nullptr;
}

uint32_t Target::readWord(uint32_t addr) {
    uint8_t b[4];
    readRaw(addr, b, 4);
    return qFromLittleEndian<quint32>(b);
}

// Without this Windows rounds every short sleep up to about 15 ms, which would dominate polling loops.
#ifdef _WIN32
Target::Target() { timeBeginPeriod(1); }
Target::~Target() { timeEndPeriod(1); }
#else
Target::Target() = default;
Target::~Target() = default;
#endif

bool Target::conditionTrue(const QString &name) {
    if (name.isEmpty()) return true;
    const auto it = m_def->conditions.constFind(name);
    if (it == m_def->conditions.constEnd()) return true;
    try { return (readWord(it->addr) & it->mask) == it->value; } catch (const LinkError &) { return false; }
}

void Target::identify(int deviceId, int revision, OpContext &ctx) {
    m_info.deviceId = deviceId;
    m_info.revision = revision;
    m_regions.clear();
    m_def = Database::instance().load(deviceId);
    m_info.name = m_def->name;
    m_info.series = m_def->series;
    m_info.cpu = m_def->cpu;

    m_info.configuration = -1;
    QHash<uint32_t, std::optional<uint32_t>> cache;
    auto reg = [&](uint32_t a) {
        auto it = cache.find(a);
        if (it == cache.end()) {
            std::optional<uint32_t> v;
            try { v = readWord(a); } catch (const LinkError &) {}
            it = cache.insert(a, v);
        }
        return *it;
    };
    for (const ConfigRule &r : m_def->rules.value(dbInterface())) {
        for (const auto &w : r.writes) {
            QByteArray v(4, 0);
            qToLittleEndian<quint32>(w.second, v.data());
            try { writeRam(w.first, v, ctx); } catch (const LinkError &) {}
            cache.clear();
        }
        const bool match = std::all_of(r.checks.begin(), r.checks.end(), [&](const RegCheck &c) {
            const auto v = reg(c.addr);
            return v && (*v & c.mask) == c.value;
        });
        if (match) { m_info.configuration = r.number; break; }
    }
    buildRegions();

    m_info.uid.clear();
    if (const uint32_t a = uidAddress(deviceId, m_def->series); a && dbInterface() == "JTAG_SWD") {
        QByteArray u(12, 0);
        auto *p = reinterpret_cast<uint8_t *>(u.data());
        try {
            if (m_def->series.contains("L0") || m_def->series.contains("L1")) { readRaw(a, p, 4); readRaw(a + 4, p + 4, 4); readRaw(a + 0x14, p + 8, 4); }
            else readRaw(a, p, 12);
            if (u != QByteArray(12, 0) && u != QByteArray(12, char(0xFF))) m_info.uid = u;
        } catch (const LinkError &) {}
    }
    try { refreshProtection(readOptions(ctx)); } catch (const LinkError &) {}
}

void Target::buildRegions() {
    for (const MemoryDef &m : m_def->memories) {
        if (m.layouts.isEmpty() || m.name == "ITCM Flash") continue;
        Region r;
        r.name = m.name;
        r.erased = m.erased;
        if (m.name == "Embedded Flash") r.kind = RegionKind::Flash;
        else if (m.name == "Data EEPROM") r.kind = RegionKind::Eeprom;
        else if (m.name == "OTP") r.kind = RegionKind::Otp;
        else if (m.name == "Embedded SRAM") r.kind = RegionKind::Ram;
        else r.kind = RegionKind::OptionArea;

        const MemoryLayout *l = nullptr;
        for (const MemoryLayout &x : m.layouts) if (x.matches(m_info.configuration)) { l = &x; break; }
        if (!l) l = &m.layouts.front();
        r.addr = l->addr;
        r.size = l->size;
        r.align = std::max(4, l->align);
        // Some definitions repeat the program flash as "Data EEPROM" to describe an alias.
        if (r.kind == RegionKind::Eeprom && (r.addr == 0x08000000 || r.addr == 0x0C000000)) continue;
        if (std::any_of(m_regions.begin(), m_regions.end(), [&](const Region &o) { return o.addr == r.addr; })) continue;

        if (r.kind == RegionKind::Flash) {
            uint32_t bytes = l->size;
            if (m.sizeReg) {
                try {
                    const uint32_t w = readWord(m.sizeReg & ~3u) >> (8 * (m.sizeReg & 3));
                    const uint32_t size = m.sizeReg == 0x40001014 ? ((w & 0xFFFF) + 1) * 4 : (w & 0xFFFF) * 1024;
                    if ((w & 0xFFFF) != 0xFFFF && size >= 4096 && size < bytes) bytes = size;
                } catch (const LinkError &) {}
            }
            r.size = bytes;
            m_info.flashKb = int(bytes / 1024);
        }
        const bool eraseBySector = r.kind == RegionKind::Flash || (r.kind == RegionKind::Eeprom && r.addr != 0x08080000);
        if (eraseBySector) {
            int idx = 0;
            // F4 and F7 parts with two banks always number the second bank from 12, whatever its size.
            const bool bank2At12 = m_info.series.contains("F4") || m_info.series.contains("F7");
            bool second = false;
            // When the size code of the device matches none of the alternatives, take the one whose
            // total size is the flash size the device reports.
            QString fallback;
            if (std::none_of(l->runs.begin(), l->runs.end(), [&](const SectorRun &x) { return conditionTrue(x.condition); })) {
                QMap<QString, uint32_t> sizes;
                for (const SectorRun &x : l->runs) sizes[x.condition] += uint32_t(x.count) * x.size;
                for (auto it = sizes.begin(); it != sizes.end(); ++it) if (it.value() == r.size) fallback = it.key();
            }
            for (const SectorRun &run : l->runs) {
                if (fallback.isEmpty() ? !conditionTrue(run.condition) : run.condition != fallback) continue;
                if (bank2At12 && run.bank == 2 && !second) { second = true; idx = 12; }
                for (int i = 0; i < run.count; ++i) {
                    const Sector s{run.addr + uint32_t(i) * run.size, run.size, run.bank, idx++};
                    if (s.addr >= r.addr && s.addr - r.addr < r.size) r.sectors.push_back(s);
                }
            }
            std::sort(r.sectors.begin(), r.sectors.end(), [](const Sector &a, const Sector &b) { return a.addr < b.addr; });
        }
        m_regions.push_back(r);
    }
    std::sort(m_regions.begin(), m_regions.end(), [](const Region &a, const Region &b) {
        return a.kind == b.kind ? a.addr < b.addr : int(a.kind) < int(b.kind);
    });
}

// -------------------------------------------------------------------------------------------- reading

void Target::requireUnprotected(const char *what) const {
    if (m_info.rdpLevel > 0)
        throw ProtectedError(QStringLiteral("The device is read-out protected (level %1). %2 is only possible after the protection "
                                            "is removed, which erases the flash.").arg(m_info.rdpLevel).arg(QLatin1String(what)));
}

QByteArray Target::read(uint32_t addr, uint32_t len, OpContext &ctx) {
    const Region *r = regionAt(addr);
    if (r && r->kind == RegionKind::Flash) requireUnprotected("Reading the flash");
    QByteArray out(qsizetype(len), 0);
    const int chunk = readChunk();
    uint32_t done = 0;
    while (done < len) {
        ctx.checkCancel();
        // Blocks stay aligned after the first one: that is what probes are fastest with.
        const uint32_t n = std::min(len - done, uint32_t(chunk) - (addr + done) % uint32_t(chunk));
        readRaw(addr + done, reinterpret_cast<uint8_t *>(out.data()) + done, int(n));
        done += n;
        ctx.progress(done, len, QStringLiteral("Reading"));
    }
    return out;
}

QVector<uint32_t> Target::compareRange(uint32_t addr, const QByteArray &expect, const QByteArray &mask, OpContext &ctx, int limit) {
    QVector<uint32_t> diff;
    const uint32_t pre = addr & 3; // word accesses only
    const uint32_t start = addr - pre, total = (uint32_t(expect.size()) + pre + 3) & ~3u;
    const int chunk = readChunk();
    QByteArray buf;
    for (uint32_t o = 0; o < total;) {
        ctx.checkCancel();
        const uint32_t n = std::min(total - o, uint32_t(chunk) - (start + o) % uint32_t(chunk));
        buf.resize(qsizetype(n));
        readRaw(start + o, reinterpret_cast<uint8_t *>(buf.data()), int(n));
        for (uint32_t i = 0; i < n; ++i) {
            const qint64 e = qint64(o) + i - pre;
            if (e < 0 || e >= expect.size() || (!mask.isEmpty() && !mask[e])) continue;
            if (buf[qsizetype(i)] != expect[e]) {
                diff.push_back(addr + uint32_t(e));
                if (diff.size() >= limit) return diff;
            }
        }
        o += n;
    }
    return diff;
}

QVector<Sector> Target::notBlank(const QVector<Sector> &sectors, OpContext &ctx) {
    QVector<Sector> out;
    QVector<QPair<uint32_t, uint32_t>> ranges;
    for (const Sector &s : sectors) ranges.push_back({s.addr, s.size});
    const auto h = hashes(ranges, ctx);
    QHash<uint32_t, Hash> blank; // by size
    for (int i = 0; i < sectors.size(); ++i) {
        const Sector &s = sectors[i];
        const Region *r = regionAt(s.addr);
        const QByteArray empty(qsizetype(s.size), char(r ? r->erased : 0xFF));
        bool isBlank;
        if (h) {
            if (!blank.contains(s.size)) blank[s.size] = hashOf(reinterpret_cast<const uint8_t *>(empty.constData()), empty.size());
            isBlank = (*h)[i] == blank[s.size];
        } else {
            isBlank = compareRange(s.addr, empty, {}, ctx, 1).isEmpty();
            ctx.progress(i + 1, sectors.size(), QStringLiteral("Blank check"));
        }
        if (!isBlank) out.push_back(s);
    }
    return out;
}

// ------------------------------------------------------------------------------------------ erasing

void Target::eraseChip(OpContext &ctx) {
    requireUnprotected("Erasing");
    ctx.progress(0, 0, QStringLiteral("Erasing the whole flash"));
    QElapsedTimer t;
    t.start();
    if (canEraseChip()) {
        doEraseChip(ctx);
    } else {
        QVector<Sector> all;
        for (const Region &r : m_regions) if (r.kind == RegionKind::Flash) all += r.sectors;
        doErase(all, ctx, [&](int n) { ctx.progress(n, all.size(), QStringLiteral("Erasing")); });
    }
    for (const Region &r : m_regions) if (r.kind == RegionKind::Flash) setState(r.addr, r.size, SectorState::Erased);
    ctx.log(LogLevel::Success, QStringLiteral("Flash erased in %1 s").arg(t.elapsed() / 1000.0, 0, 'f', 2));
}

void Target::eraseSectors(const QVector<Sector> &sectors, OpContext &ctx) {
    requireUnprotected("Erasing");
    if (sectors.isEmpty()) return;
    QElapsedTimer t;
    t.start();
    int before = 0;
    doErase(sectors, ctx, [&](int n) {
        for (; before < n; ++before) setState(sectors[before].addr, sectors[before].size, SectorState::Erased);
        ctx.progress(n, sectors.size(), QStringLiteral("Erasing"));
    });
    ctx.log(LogLevel::Success, QStringLiteral("%1 sector(s) erased in %2 s").arg(sectors.size()).arg(t.elapsed() / 1000.0, 0, 'f', 2));
}

// ---------------------------------------------------------------------------------------- programming

namespace {
struct Piece { const Region *region; uint32_t addr; QByteArray bytes; };

struct Staged {
    const Region *region = nullptr;
    Sector sector;
    QByteArray data;                                // whole sector, padded with the erased value
    QVector<QPair<uint32_t, uint32_t>> ranges;      // offset, length that must hold the data (aligned)
    bool write = true, blank = false;
    bool covered() const { return ranges.size() == 1 && ranges[0].first == 0 && ranges[0].second == sector.size; }
};
} // namespace

struct Target::Plan {
    QVector<Piece> ram, bytes;                      // written as they are / memories without sectors
    std::vector<Staged> sectors;
};

ProgramResult Target::program(const Image &image, const ProgramOptions &opt, OpContext &ctx) {
    QElapsedTimer timer;
    timer.start();
    ProgramResult res;
    Plan plan;

    // ---- distribute the file over the memories of the device
    const Region *flash = nullptr;
    for (const Region &r : m_regions) if (r.kind == RegionKind::Flash) { flash = &r; break; }
    auto mapAddress = [&](uint32_t a) {
        if (regionAt(a) || !flash) return a;
        // The same flash is visible at other addresses: boot alias, ITCM bus (F7), TrustZone aliases.
        for (uint32_t alias : {0x00000000u, 0x00200000u, 0x08000000u, 0x0C000000u})
            if (a >= alias && a - alias < flash->size && (alias != 0x00200000u || m_def->series.contains("F7"))) return a - alias + flash->addr;
        return a;
    };
    bool mapped = false;
    for (const Segment &seg : HexFile::normalize(image)) {
        uint32_t off = 0;
        while (off < uint32_t(seg.bytes.size())) {
            const uint32_t fileAddr = seg.addr + off, a = mapAddress(fileAddr);
            mapped |= a != fileAddr;
            const Region *r = regionAt(a);
            if (!r) throw LinkError(QStringLiteral("The file has data at %1, which is not a memory of the %2 (flash: %3 KB). "
                                                   "Is it the right file for this device?").arg(hex(fileAddr), m_info.name).arg(m_info.flashKb));
            const uint32_t n = std::min(uint32_t(seg.bytes.size()) - off, r->end() - a);
            const Piece p{r, a, seg.bytes.mid(off, n)};
            off += n;
            res.bytes += n;
            switch (r->kind) {
            case RegionKind::Ram: plan.ram.push_back(p); break;
            case RegionKind::OptionArea:
                ctx.log(LogLevel::Warning, QStringLiteral("Option byte data at %1 in the file was ignored. Use the option bytes page instead.").arg(hex(fileAddr)));
                break;
            case RegionKind::Otp:
                if (!opt.allowOtp) throw LinkError(QStringLiteral("The file writes one-time-programmable memory at %1. This cannot be undone and must be allowed explicitly.").arg(hex(fileAddr)));
                plan.bytes.push_back(p);
                break;
            case RegionKind::Flash: case RegionKind::Eeprom: case RegionKind::External:
                if (r->sectors.isEmpty()) { plan.bytes.push_back(p); break; }
                for (uint32_t o = 0; o < n;) {
                    const uint32_t at = a + o;
                    auto it = std::upper_bound(r->sectors.begin(), r->sectors.end(), at, [](uint32_t v, const Sector &s) { return v < s.addr; });
                    if (it == r->sectors.begin() || at >= (it - 1)->end())
                        throw LinkError(QStringLiteral("The file has data at %1, where this device has no flash").arg(hex(at)));
                    const Sector &s = *(it - 1);
                    if (plan.sectors.empty() || plan.sectors.back().sector.addr != s.addr) {
                        const auto known = std::find_if(plan.sectors.begin(), plan.sectors.end(), [&](const Staged &x) { return x.sector.addr == s.addr; });
                        if (known != plan.sectors.end()) std::rotate(known, known + 1, plan.sectors.end());
                        else plan.sectors.push_back({r, s, QByteArray(qsizetype(s.size), char(r->erased)), {}});
                    }
                    Staged &st = plan.sectors.back();
                    const uint32_t so = at - s.addr, len = std::min(n - o, s.size - so);
                    memcpy(st.data.data() + so, p.bytes.constData() + o, len);
                    const uint32_t al = uint32_t(r->align);
                    const uint32_t from = so / al * al, to = std::min(s.size, (so + len + al - 1) / al * al);
                    if (!st.ranges.isEmpty() && from <= st.ranges.back().first + st.ranges.back().second && from >= st.ranges.back().first)
                        st.ranges.back().second = std::max(st.ranges.back().second, to - st.ranges.back().first);
                    else st.ranges.push_back({from, to - from});
                    o += len;
                }
                break;
            }
        }
    }
    if (mapped) ctx.log(LogLevel::Info, QStringLiteral("The file uses an alias address of the flash; writing to %1").arg(hex(flash->addr)));
    std::sort(plan.sectors.begin(), plan.sectors.end(), [](const Staged &a, const Staged &b) { return a.sector.addr < b.sector.addr; });
    if (!plan.sectors.empty() || !plan.bytes.isEmpty()) requireUnprotected("Programming");
    res.sectors = int(plan.sectors.size());

    // ---- progress over all steps
    qint64 total = 1, base = 0;
    QString stage;
    auto report = [&](qint64 v) { ctx.progress(std::min(base + v, total), total, stage); };
    for (const Staged &s : plan.sectors) total += s.sector.size / 4 + s.sector.size + s.sector.size / 8;

    // ---- find out what is already there
    if (opt.eraseChip) {
        eraseChip(ctx);
        for (Staged &s : plan.sectors) s.blank = true;
    } else if (!plan.sectors.empty()) {
        ctx.progress(0, total, QStringLiteral("Comparing with the device"));
        QVector<QPair<uint32_t, uint32_t>> ask;
        for (const Staged &s : plan.sectors) {
            ask.push_back({s.sector.addr, s.sector.size});
            if (s.covered()) continue;                   // one hash answers both questions
            for (const auto &r : s.ranges) ask.push_back({s.sector.addr + r.first, r.second});
        }
        if (const auto h = hashes(ask, ctx)) {
            int i = 0;
            for (Staged &s : plan.sectors) {
                const QByteArray empty(qsizetype(s.sector.size), char(s.region->erased));
                s.blank = (*h)[i++] == hashOf(reinterpret_cast<const uint8_t *>(empty.constData()), empty.size());
                bool same = true;
                if (s.covered()) same = (*h)[i - 1] == hashOf(reinterpret_cast<const uint8_t *>(s.data.constData()), s.data.size());
                else for (const auto &r : s.ranges)
                    same &= (*h)[i++] == hashOf(reinterpret_cast<const uint8_t *>(s.data.constData()) + r.first, r.second);
                if (same && opt.skipSame) {
                    s.write = false;
                    ++res.skipped;
                    setState(s.sector.addr, s.sector.size, SectorState::Same);
                }
            }
        }
        if (opt.keepRest) {
            for (Staged &s : plan.sectors) {
                if (!s.write || s.blank) continue;
                if (s.covered()) continue;
                QByteArray old(qsizetype(s.sector.size), 0);
                for (int o = 0; o < old.size(); o += readChunk())
                    readRaw(s.sector.addr + uint32_t(o), reinterpret_cast<uint8_t *>(old.data()) + o, int(std::min<qsizetype>(readChunk(), old.size() - o)));
                // Padding bytes inside the aligned ranges keep their old value as well.
                QByteArray merged = old;
                for (const Segment &seg : HexFile::normalize(image)) {
                    const uint32_t sa = mapAddress(seg.addr);
                    const uint32_t lo = std::max(sa, s.sector.addr), hi = std::min(sa + uint32_t(seg.bytes.size()), s.sector.end());
                    if (lo < hi) memcpy(merged.data() + (lo - s.sector.addr), seg.bytes.constData() + (lo - sa), hi - lo);
                }
                s.data = merged;
                s.ranges = {{0, s.sector.size}};
            }
        }
    }

    // ---- erase
    QVector<Sector> erase;
    for (const Staged &s : plan.sectors) if (s.write && !s.blank) erase.push_back(s.sector);
    if (!erase.isEmpty()) {
        stage = QStringLiteral("Erasing");
        report(0);
        bool whole = false;
        // Many small pages: one chip erase is much faster, as long as nothing else would be lost.
        const bool hasEeprom = std::any_of(m_regions.begin(), m_regions.end(), [](const Region &r) { return r.kind == RegionKind::Eeprom; });
        if (erase.size() > 24 && canEraseChip() && !hasEeprom && flash && erase.front().addr >= flash->addr && erase.back().addr < flash->end()
            && !m_info.series.contains("WB")) {
            QVector<Sector> others;
            for (const Sector &s : flash->sectors)
                if (std::none_of(plan.sectors.begin(), plan.sectors.end(), [&](const Staged &x) { return x.write && x.sector.addr == s.addr; })) others.push_back(s);
            // Skipping unchanged sectors would be pointless then, so only when there are none.
            if (res.skipped == 0) whole = hashes({{flash->addr, 4}}, ctx).has_value() && notBlank(others, ctx).isEmpty();
        }
        if (whole) {
            doEraseChip(ctx);
            for (const Sector &s : std::as_const(erase)) setState(s.addr, s.size, SectorState::Erased);
        } else {
            QVector<qint64> sum{0};
            for (const Sector &s : std::as_const(erase)) sum.push_back(sum.back() + s.size / 4);
            int before = 0;
            doErase(erase, ctx, [&](int n) {
                for (; before < n; ++before) setState(erase[before].addr, erase[before].size, SectorState::Erased);
                report(sum[n]);
            });
        }
        res.erased = int(erase.size());
    }
    for (const Staged &s : plan.sectors) base += s.sector.size / 4;

    // ---- write: consecutive data in one go, leaving out blocks that stay erased
    stage = QStringLiteral("Programming");
    report(0);
    struct Run { const Region *region; uint32_t addr; QByteArray data; };
    std::vector<Run> runs;
    qint64 toWrite = 0;
    for (const Staged &s : plan.sectors) {
        if (!s.write) continue;
        const QByteArray empty(1024, char(s.region->erased));
        for (const auto &r : s.ranges) {
            for (uint32_t o = r.first; o < r.first + r.second;) {
                const uint32_t n = std::min(r.first + r.second - o, 1024 - o % 1024);
                if (memcmp(s.data.constData() + o, empty.constData(), n) != 0) {
                    const uint32_t a = s.sector.addr + o;
                    if (runs.empty() || runs.back().region != s.region || runs.back().addr + uint32_t(runs.back().data.size()) != a || runs.back().data.size() >= 256 * 1024)
                        runs.push_back({s.region, a, {}});
                    runs.back().data.append(s.data.constData() + o, n);
                    toWrite += n;
                }
                o += n;
            }
        }
    }
    const qint64 writeSpan = std::max<qint64>(1, [&] { qint64 v = 0; for (const Staged &s : plan.sectors) v += s.sector.size; return v; }());
    qint64 finished = 0;
    size_t cursor = 0;
    for (const Run &r : runs) {
        doWrite(*r.region, r.addr, r.data, ctx, [&](qint64 n) {
            const uint32_t at = r.addr + uint32_t(n);
            while (cursor < plan.sectors.size()) {
                const Staged &s = plan.sectors[cursor];
                if (s.sector.end() <= at) { if (s.write) setState(s.sector.addr, s.sector.size, SectorState::Written); ++cursor; continue; }
                if (s.sector.addr < at && s.write) setState(s.sector.addr, s.sector.size, SectorState::Writing);
                break;
            }
            report((finished + n) * writeSpan / std::max<qint64>(1, toWrite));
        });
        finished += r.data.size();
    }
    for (; cursor < plan.sectors.size(); ++cursor)
        if (plan.sectors[cursor].write) setState(plan.sectors[cursor].sector.addr, plan.sectors[cursor].sector.size, SectorState::Written);
    for (const Piece &p : std::as_const(plan.bytes)) {
        // EEPROM words are erased automatically; keep neighbouring bytes inside the programming unit.
        const uint32_t al = uint32_t(p.region->align), from = p.addr / al * al, to = (p.addr + uint32_t(p.bytes.size()) + al - 1) / al * al;
        QByteArray d(qsizetype(to - from), 0);
        readRaw(from, reinterpret_cast<uint8_t *>(d.data()), int(std::min<uint32_t>(al, to - from)));
        if (to - from > al) readRaw(to - al, reinterpret_cast<uint8_t *>(d.data()) + (to - from - al), int(al));
        memcpy(d.data() + (p.addr - from), p.bytes.constData(), size_t(p.bytes.size()));
        doWrite(*p.region, from, d, ctx, [&](qint64 n) { ctx.progress(n, d.size(), QStringLiteral("Programming %1").arg(p.region->name)); });
        toWrite += d.size();
    }
    res.written = toWrite;
    base += writeSpan;

    // ---- verify
    if (opt.verify && (toWrite > 0 || opt.fullReadback)) {
        stage = QStringLiteral("Verifying");
        report(0);
        beforeVerify(ctx);
        QVector<QPair<uint32_t, uint32_t>> ask;
        for (const Staged &s : plan.sectors)
            if (s.write || opt.fullReadback) for (const auto &r : s.ranges) ask.push_back({s.sector.addr + r.first, r.second});
        std::optional<QVector<Hash>> h;
        if (!opt.fullReadback && !ask.isEmpty()) h = hashes(ask, ctx);
        int i = 0;
        qint64 done = 0;
        for (const Staged &s : plan.sectors) {
            if (!s.write && !opt.fullReadback) continue;
            for (const auto &r : s.ranges) {
                const QByteArray want = QByteArray::fromRawData(s.data.constData() + r.first, r.second);
                if (h && (*h)[i++] == hashOf(reinterpret_cast<const uint8_t *>(want.constData()), want.size())) continue;
                const auto diff = compareRange(s.sector.addr + r.first, want, {}, ctx, 1);
                if (diff.isEmpty()) continue;
                setState(s.sector.addr, s.sector.size, SectorState::Failed);
                uint8_t got = 0;
                readRaw(diff[0], &got, 1);
                throw LinkError(QStringLiteral("Verification failed at %1: expected %2, the device has %3").arg(hex(diff[0]),
                    hex(uint8_t(s.data[qsizetype(diff[0] - s.sector.addr)]), 2), hex(got, 2)));
            }
            setState(s.sector.addr, s.sector.size, SectorState::Verified);
            done += s.sector.size / 8;
            report(done);
        }
        for (const Piece &p : std::as_const(plan.bytes)) {
            const auto diff = compareRange(p.addr, p.bytes, {}, ctx, 1);
            if (!diff.isEmpty()) throw LinkError(QStringLiteral("Verification of the %1 failed at %2").arg(p.region->name, hex(diff[0])));
        }
    }
    for (const Piece &p : std::as_const(plan.ram)) {
        writeRam(p.addr, p.bytes, ctx);
        if (opt.verify) {
            const auto diff = compareRange(p.addr, p.bytes, {}, ctx, 1);
            if (!diff.isEmpty()) throw LinkError(QStringLiteral("The RAM at %1 does not hold the written data").arg(hex(diff[0])));
        }
    }
    ctx.progress(total, total, QStringLiteral("Done"));
    res.ms = timer.elapsed();
    ctx.log(LogLevel::Success, QStringLiteral("%1 programmed%2 in %3 s: %4 of %5 sectors changed, %6 written").arg(kb(res.bytes),
        opt.verify ? QStringLiteral(" and verified") : QString()).arg(double(res.ms) / 1000.0, 0, 'f', 2)
        .arg(res.sectors - res.skipped).arg(res.sectors).arg(kb(res.written)));
    return res;
}

QVector<uint32_t> Target::verify(const Image &image, OpContext &ctx, int limit) {
    QVector<uint32_t> diff;
    struct Block { uint32_t addr; QByteArray data; };
    std::vector<Block> blocks;
    const Region *flash = nullptr;
    for (const Region &r : m_regions) if (r.kind == RegionKind::Flash) { flash = &r; break; }
    qint64 total = 0;
    for (const Segment &s : HexFile::normalize(image)) {
        uint32_t a = s.addr;
        if (!regionAt(a) && flash)
            for (uint32_t alias : {0x00000000u, 0x08000000u, 0x0C000000u}) if (a >= alias && a - alias < flash->size) { a = a - alias + flash->addr; break; }
        const Region *r = regionAt(a);
        if (r && r->kind == RegionKind::Flash) requireUnprotected("Verifying");
        for (uint32_t o = 0; o < uint32_t(s.bytes.size());) {
            const uint32_t n = std::min<uint32_t>(uint32_t(s.bytes.size()) - o, 16384 - (a + o) % 16384);
            blocks.push_back({a + o, s.bytes.mid(o, n)});
            total += n;
            o += n;
        }
    }
    QVector<QPair<uint32_t, uint32_t>> ask;
    for (const Block &b : blocks) if (!(b.addr & 3) && !(b.data.size() & 3)) ask.push_back({b.addr, uint32_t(b.data.size())});
    std::optional<QVector<Hash>> h;
    if (!ask.isEmpty()) h = hashes(ask, ctx);
    int i = 0;
    qint64 done = 0;
    for (const Block &b : blocks) {
        const bool aligned = !(b.addr & 3) && !(b.data.size() & 3);
        const bool same = h && aligned && (*h)[i] == hashOf(reinterpret_cast<const uint8_t *>(b.data.constData()), b.data.size());
        if (aligned) ++i;
        if (!same) diff += compareRange(b.addr, b.data, {}, ctx, limit - int(diff.size()));
        done += b.data.size();
        ctx.progress(done, total, QStringLiteral("Verifying"));
        if (diff.size() >= limit) break;
    }
    return diff;
}

// --------------------------------------------------------------------------------------- option bytes

QVector<const ObBank *> Target::banks() const {
    QVector<const ObBank *> out;
    for (const ObBank &b : m_def->optionBanks) {
        // Addresses that only exist inside ST's own tool (handled by a boot ROM protocol).
        if (b.addr == 0xF9F9F9F9 || b.addr == 0xEFFFFFFF || !b.size) continue;
        if (b.matches(dbInterface(), m_info.configuration)) out.push_back(&b);
    }
    return out;
}

QVector<OptionItem> Target::readOptions(OpContext &) {
    QVector<OptionItem> items;
    QSet<QString> writable;
    QHash<uint32_t, std::optional<uint32_t>> cache;
    int errors = 0;
    QString lastError;
    auto usable = [&](const ObBit &b) {
        return (b.configs.isEmpty() || b.configs.contains(m_info.configuration)) && conditionTrue(b.condition);
    };
    for (const ObBank *bank : banks())
        for (const ObField &f : bank->fields)
            for (const ObBit &b : f.bits) if (b.access.contains('W') && usable(b)) writable.insert(b.name);
    QSet<QString> seen;
    for (const ObBank *bank : banks()) {
        for (const ObField &f : bank->fields) {
            for (const ObBit &b : f.bits) {
                if (!b.access.contains('R') || seen.contains(b.name) || !usable(b)) continue;
                if (!cache.contains(f.addr)) {
                    std::optional<uint32_t> v;
                    try { v = readWord(f.addr & ~3u) >> (8 * (f.addr & 3)); }
                    catch (const LinkError &e) { ++errors; lastError = e.message(); }
                    cache.insert(f.addr, v);
                }
                const auto v = cache.value(f.addr);
                if (!v) continue;
                seen.insert(b.name);
                OptionItem it;
                it.category = f.category; it.name = b.name; it.description = b.description; it.access = b.access;
                it.addr = f.addr; it.offset = b.offset; it.width = b.width;
                it.value = (*v & b.mask()) >> b.offset;
                it.values = b.values; it.byBit = b.byBit;
                it.writable = writable.contains(b.name);
                it.hasEquation = b.hasEquation; it.eqMul = b.eqMul; it.eqOff = b.eqOff;
                items.push_back(it);
            }
        }
    }
    // The register view (F1, L0/L1) shows protection as one bit; the values to write are in the other bank.
    for (OptionItem &it : items) {
        if (it.name != "RDP" || it.width != 1) continue;
        for (const ObBank *bank : banks()) for (const ObField &f : bank->fields) for (const ObBit &b : f.bits)
            if (b.name == "RDP" && b.access == "W" && !b.values.isEmpty()) {
                const uint32_t raw = it.value;
                it.values = b.values;
                it.width = b.width;
                it.value = raw ? (b.values.size() > 1 ? b.values[1].value : 0xBB) : b.values[0].value;
            }
    }
    if (items.isEmpty() && errors) throw LinkError(QStringLiteral("The option bytes cannot be read: %1").arg(lastError));
    return items;
}

void Target::refreshProtection(const QVector<OptionItem> &items) {
    int level = 0;
    for (const OptionItem &it : items) {
        const uint32_t v = it.value;
        if (it.name == "RDP") {
            const bool f1 = m_info.series.contains("F1");
            level = it.width == 1 ? int(v) : v == (f1 ? 0xA5u : 0xAAu) ? 0 : v == 0xCC && !f1 ? 2 : 1;
        }
        else if (it.name == "PRODUCT_STATE") level = v == 0x5C ? 2 : (v == 0x2E || v == 0xC6 || v == 0x72 || v == 0x9A || v == 0xA3) ? 1 : 0;
        else if (it.name == "RDP_level") level = v == 0x72 ? 2 : v == 0xD1 ? 1 : 0;
    }
    if (level != m_info.rdpLevel) {
        m_info.rdpLevel = level;
        if (onInfo) onInfo(m_info);
    }
}

void Target::writeOptions(const OptionChanges &changes, OpContext &ctx) {
    if (changes.isEmpty()) return;
    const QVector<OptionItem> before = readOptions(ctx);
    QHash<QString, uint32_t> current;
    for (const OptionItem &it : before) current.insert(it.name, it.value);
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const auto known = std::find_if(before.begin(), before.end(), [&](const OptionItem &o) { return o.name == it.key(); });
        if (known == before.end()) throw LinkError(QStringLiteral("This device has no option \"%1\"").arg(it.key()));
        if (!known->writable) throw LinkError(QStringLiteral("The option \"%1\" is read-only").arg(it.key()));
        if (known->width < 32 && it.value() >> known->width)
            throw LinkError(QStringLiteral("%1 does not fit in the option \"%2\" (%3 bit)").arg(hex(it.value(), 1), it.key()).arg(known->width));
    }

    struct Job { uint32_t bank; QByteArray data; bool protects; };
    QVector<Job> jobs;
    QSet<QString> handled;
    for (const ObBank *bank : banks()) {
        bool touched = false;
        QByteArray buf(qsizetype(bank->size), char(0xFF));
        // Start from what is stored so that reserved bits keep their value.
        try { readRaw(bank->addr, reinterpret_cast<uint8_t *>(buf.data()), int(bank->size & ~3u)); } catch (const LinkError &) {}
        bool protects = false;
        for (const ObField &f : bank->fields) {
            if (f.addr < bank->addr || f.addr - bank->addr + 4 > bank->size) {
                if (f.addr < bank->addr || f.addr - bank->addr + uint32_t(f.size) > bank->size) continue;
            }
            for (const ObBit &b : f.bits) {
                if (!b.access.contains('W') || (!b.configs.isEmpty() && !b.configs.contains(m_info.configuration)) || !conditionTrue(b.condition)) continue;
                const bool change = changes.contains(b.name);
                if (!change && !current.contains(b.name)) continue;
                if (change && !handled.contains(b.name)) { touched = true; handled.insert(b.name); if (b.name == "RDP" || b.name == "PRODUCT_STATE") protects = true; }
                const uint32_t v = (change ? changes.value(b.name) : current.value(b.name)) << b.offset & b.mask();
                const uint32_t m = b.mask();
                for (int i = 0; i < 4; ++i) {
                    const qsizetype o = qsizetype(f.addr - bank->addr) + i;
                    if (o >= buf.size() || !(m >> (8 * i) & 0xFF)) continue;
                    buf[o] = char((uint8_t(buf[o]) & ~(m >> (8 * i))) | (v >> (8 * i) & 0xFF));
                }
            }
        }
        if (touched) jobs.push_back({bank->addr, buf, protects});
    }
    if (jobs.isEmpty()) throw LinkError(QStringLiteral("These option bytes cannot be written over this connection"));
    // Protection last: afterwards the other options may no longer be reachable.
    std::stable_sort(jobs.begin(), jobs.end(), [](const Job &a, const Job &b) { return a.protects < b.protects; });
    int n = 0;
    for (const Job &j : std::as_const(jobs)) {
        ctx.progress(n++, jobs.size(), QStringLiteral("Writing option bytes"));
        doWriteOption(j.bank, j.data, ctx);
        afterOptions(ctx);
    }
    ctx.progress(1, 1, QStringLiteral("Writing option bytes"));

    QVector<OptionItem> after;
    try {
        after = readOptions(ctx);
    } catch (const LinkError &e) {
        ctx.log(LogLevel::Warning, QStringLiteral("The option bytes were written but cannot be read back: %1").arg(e.message()));
        return;
    }
    refreshProtection(after);
    QStringList bad;
    for (const OptionItem &it : std::as_const(after)) {
        if (!changes.contains(it.name) || it.value == changes.value(it.name)) continue;
        // Every value except level 0 and level 2 means level 1.
        if (it.name == "RDP" && m_info.rdpLevel == 1 && it.value != 0xAA && it.value != 0xA5 && changes.value("RDP") != 0xCC && changes.value("RDP") != 0xAA) continue;
        bad << QStringLiteral("%1 is %2 instead of %3").arg(it.name, hex(it.value, 1), hex(changes.value(it.name), 1));
    }
    if (!bad.isEmpty()) throw LinkError(QStringLiteral("The option bytes were not accepted: %1").arg(bad.join(QStringLiteral(", "))));
    ctx.log(LogLevel::Success, QStringLiteral("%1 option(s) written and checked").arg(changes.size()));
}

void Target::removeProtection(OpContext &ctx) {
    if (m_info.rdpLevel == 2) throw LinkError(QStringLiteral("Read-out protection level 2 is permanent and cannot be removed"));
    if (m_info.rdpLevel == 0) { ctx.log(LogLevel::Info, QStringLiteral("The device is not read-out protected")); return; }
    const auto items = readOptions(ctx);
    for (const OptionItem &it : items) {
        if (it.name != "RDP") continue;
        ctx.log(LogLevel::Info, QStringLiteral("Removing the read-out protection. The device erases its flash; this can take up to a minute."));
        writeOptions({{QStringLiteral("RDP"), m_info.series.contains("F1") ? 0xA5u : 0xAAu}}, ctx);
        if (m_info.rdpLevel) throw LinkError(QStringLiteral("The device is still protected. Disconnect its power for a moment and try again."));
        ctx.log(LogLevel::Success, QStringLiteral("Read-out protection removed, the flash is empty"));
        return;
    }
    throw LinkError(QStringLiteral("This device can only be opened with debug authentication (certificate or password). Use STM32CubeProgrammer for that step."));
}

} // namespace ast::stm32
