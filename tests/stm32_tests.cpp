// STM32 tests: run on the PC, no hardware needed. The real flash loaders are executed by the core
// emulator against a model of the flash controller.
#include "stm32/CortexTarget.h"
#include "stm32/DfuBoot.h"
#include "stm32/ProgramJob.h"
#include "stm32/Swo.h"
#include "stm32/UartBoot.h"
#include "stm32/SimChip.h"
#include "stm32/Stm32Db.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTextStream>
#include <cstdio>

using namespace ast;
using namespace ast::stm32;

static int g_pass = 0, g_fail = 0;
#define CHECK(cond) do { if (cond) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_MSG(cond, msg) do { if (cond) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d  %s  [%s]\n", __FILE__, __LINE__, #cond, qPrintable(msg)); } } while (0)

namespace {
struct LogContext : OpContext {
    QStringList lines;
    bool verbose = false;
    void log(LogLevel, const QString &m) override { lines << m; if (verbose) std::printf("    %s\n", qPrintable(m)); }
    void progress(qint64 d, qint64 t, const QString &) override { if (t > 0 && (d < 0 || d > t)) badProgress = true; }
    bool cancelled() const override { return cancel; }
    bool cancel = false, badProgress = false;
};

struct Rig {
    std::shared_ptr<SimChip> chip;
    SimLink *link = nullptr;
    std::unique_ptr<CortexTarget> t;
    LogContext ctx;
    explicit Rig(int id, int kb, std::optional<SimChip::Model> model = {}) {
        auto def = Database::instance().load(id);
        chip = std::make_shared<SimChip>(*def, kb, model.value_or(SimChip::modelFor(id)));
        attach();
    }
    void attach() {
        auto l = std::make_unique<SimLink>(chip, false);
        link = l.get();
        t = std::make_unique<CortexTarget>(std::move(l), DebugOptions{});
    }
};

QByteArray pattern(int n, uint32_t seed) {
    QByteArray b(n, 0);
    uint32_t x = seed;
    for (char &c : b) { x = x * 1664525u + 1013904223u; c = char(x >> 24); }
    return b;
}

template <class F> QString errorOf(F f) {
    try { f(); } catch (const Cancelled &) { return QStringLiteral("cancelled"); } catch (const std::exception &e) { return QString::fromUtf8(e.what()); }
    return {};
}
} // namespace

// Every device of the database: definitions are usable and the flash loader programs, erases and
// writes option bytes.
static void testAllDevices(bool verbose, int part, int parts) {
    Database &db = Database::instance();
    int loaders = 0, full = 0;
    int number = 0;
    for (const DeviceInfo &d : db.index()) {
        if (number++ % parts != part) continue;
        std::shared_ptr<const DeviceDef> def;
        const QString err = errorOf([&] { def = db.load(d.id); });
        CHECK_MSG(err.isEmpty() && def, d.name + ": " + err);
        if (!def || !db.hasFlashLoader(d.id)) { if (verbose) std::printf("0x%03X %-40s no loader\n", d.id, qPrintable(d.name)); continue; }
        const MemoryDef *fl = def->memory("Embedded Flash");
        if (!fl || fl->layouts.isEmpty()) { if (verbose) std::printf("0x%03X %-40s no internal flash\n", d.id, qPrintable(d.name)); continue; }
        const int kb = fl && !fl->layouts.isEmpty() ? int(fl->layouts.front().size / 1024) : 64;
        ++loaders;
        const bool f1 = SimChip::modelFor(d.id) == SimChip::Model::F1;
        Rig r(d.id, kb, f1 ? SimChip::Model::F1 : SimChip::Model::Generic);
        QString step = "connect", optionNote;
        const QString e = errorOf([&] {
            r.t->connect(r.ctx);
            step = "init";
            r.t->useLoader(false, r.ctx);
            step = "write";
            const Region *flash = nullptr;
            for (const Region &x : r.t->regions()) if (x.kind == RegionKind::Flash) { flash = &x; break; }
            if (!flash) throw LinkError("no flash region");
            if (flash->sectors.isEmpty()) throw LinkError("no sectors");
            Image img{{flash->addr, pattern(std::min(20000, kb * 512), uint32_t(d.id))}};
            ProgramOptions o;
            const ProgramResult res = r.t->program(img, o, r.ctx);
            if (r.chip->flash.left(img[0].bytes.size()) != img[0].bytes) throw LinkError("flash content is wrong");
            step = "reprogram";
            if (r.t->program(img, o, r.ctx).skipped != res.sectors) throw LinkError("unchanged sectors were not skipped");
            step = "erase";
            // Exactly the requested sectors: the same number of steps as erasing them one at a time.
            auto cost = [&](int first, int n, bool raw) {
                const qsizetype before = r.chip->writes.size();
                const quint64 count = r.chip->eraseCount;
                if (!raw) r.t->eraseSectors(flash->sectors.mid(first, n), r.ctx);
                else if (r.t->callLoader("SectorErase", {flash->sectors[first].addr, flash->sectors[first].addr, 2}, 5000, r.ctx) != 1) throw LinkError("SectorErase reports an error");
                return f1 ? qint64(r.chip->eraseCount - count) : qint64(r.chip->writes.size() - before);
            };
            if (flash->sectors.size() >= 4) {
                r.t->useLoader(false, r.ctx);
                cost(0, 1, true);
                const qint64 raw = cost(0, 1, true), one = cost(0, 1, false), two = cost(0, 2, false), three = cost(0, 3, false);
                if (raw <= 0 || one != raw || two <= one || three - two != two - one) throw LinkError(QStringLiteral("erase cost %1/%2/%3/%4").arg(raw).arg(one).arg(two).arg(three));
            }
            step = "options";
            // Change one harmless option and look for it in what the loader wrote to the flash controller.
            r.chip->writes.clear();
            QString name;
            uint32_t value = 0;
            for (const OptionItem &it : r.t->readOptions(r.ctx))
                if (it.writable && it.width == 1 && !it.name.contains("RDP") && !it.name.contains("LOCK") && !it.name.contains("TZEN") && irreversibleReason(it.name, 1).isEmpty()) { name = it.name; value = it.value ^ 1; break; }
            if (name.isEmpty()) { optionNote = "no simple option"; return; }
            const QString oe = errorOf([&] { r.t->writeOptions({{name, value}}, r.ctx); });
            if (f1) { if (!oe.isEmpty()) throw LinkError(oe); optionNote = name + " ok"; return; }
            bool found = false;
            for (const ObBank &b : def->optionBanks) for (const ObField &f : b.fields) for (const ObBit &t : f.bits) {
                if (t.name != name || !t.access.contains('W')) continue;
                for (const auto &w : r.chip->writes) {
                    if (w.first == f.addr && (w.second & t.mask()) >> t.offset == value) found = true;
                    if (w.first == f.addr + uint32_t(t.offset) / 16 * 2 && t.offset >= 16 && (w.second >> (t.offset - 16) & 1) == value) found = true;
                }
            }
            optionNote = name + (found ? " ok" : " NOT WRITTEN " + oe);
            if (!found) throw LinkError(name + " was not written: " + oe);
        });
        CHECK_MSG(e.isEmpty(), QStringLiteral("0x%1 %2: %3").arg(d.id, 3, 16).arg(step, e));
        if (e.isEmpty()) ++full;
        if (verbose || !e.isEmpty())
            std::printf("0x%03X %-44s cfg %2d %5d KB  %s%s%s\n", d.id, qPrintable(d.name.left(44)), r.t->info().configuration, r.t->info().flashKb,
                        e.isEmpty() ? qPrintable("ok, option " + optionNote) : qPrintable(step), e.isEmpty() ? "" : ": ", qPrintable(e + (r.chip->lastError.isEmpty() ? QString() : " / " + r.chip->lastError)));
    }
    std::printf("devices: %d, flash loaders: %d, working on the simulated core: %d\n", int(db.index().size()), loaders, full);
}

static uint32_t rdpValue(CortexTarget &t, OpContext &ctx) {
    for (const OptionItem &it : t.readOptions(ctx)) if (it.name == "RDP") return it.value;
    return 0xFFFF;
}

// F1, F4 and G4: controller models that enforce unlock sequences, erase state and protection.
static void testFamily(int id, int kb) {
    std::printf("[family] 0x%03X\n", id);
    Rig r(id, kb);
    CHECK_MSG(errorOf([&] { r.t->connect(r.ctx); }).isEmpty(), r.ctx.lines.join("; "));
    CHECK(r.t->info().deviceId == id && r.t->info().flashKb == kb);
    CHECK(r.t->info().uid.size() == 12 && r.t->info().rdpLevel == 0);
    const Region *flash = nullptr;
    for (const Region &x : r.t->regions()) if (x.kind == RegionKind::Flash) flash = &x;
    if (!flash) { CHECK(false); return; }
    int states[8] = {};
    r.t->onSector = [&](uint32_t, uint32_t, SectorState s) { ++states[int(s)]; };

    // program + verify over several sectors, starting at the vector table
    const QByteArray fw = pattern(int(flash->sectors[0].size * 3 + 300), 1);
    Image img{{flash->addr, fw}};
    ProgramResult res;
    auto prog = [&](const Image &i, const ProgramOptions &o = {}) { return errorOf([&] { res = r.t->program(i, o, r.ctx); }); };
    QString e = prog(img);
    CHECK_MSG(e.isEmpty(), e);
    CHECK(r.chip->flash.left(fw.size()) == fw);
    CHECK(res.sectors == 4 && res.skipped == 0 && res.erased == 0);  // chip was blank: nothing to erase
    CHECK(states[int(SectorState::Verified)] == 4);

    // the same again: nothing to do
    e = prog(img);
    CHECK(e.isEmpty() && res.skipped == 4 && res.written == 0);

    // one byte changed in sector 1: only that sector
    Image img2 = img;
    img2[0].bytes[qsizetype(flash->sectors[1].addr - flash->addr) + 5] = char(~img2[0].bytes[qsizetype(flash->sectors[1].addr - flash->addr) + 5]);
    e = prog(img2);
    CHECK_MSG(e.isEmpty() && res.skipped == 3 && res.erased == 1, e);
    CHECK(r.chip->flash.left(fw.size()) == img2[0].bytes);
    CHECK(errorOf([&] { CHECK(r.t->verify(img2, r.ctx).isEmpty()); }).isEmpty());
    CHECK(errorOf([&] { const auto d = r.t->verify(img, r.ctx); CHECK(d.size() == 1 && d[0] == flash->sectors[1].addr + 5); }).isEmpty());

    // small patch: by default the rest of the sector is erased, with keepRest it survives
    ProgramOptions keep;
    keep.keepRest = true;
    const Image patch{{flash->sectors[2].addr + 9, QByteArray("PATCH")}};
    e = prog(patch, keep);
    QByteArray expect = img2[0].bytes;
    expect.replace(qsizetype(flash->sectors[2].addr - flash->addr) + 9, 5, "PATCH");
    CHECK_MSG(e.isEmpty() && r.chip->flash.left(fw.size()) == expect, e);
    e = prog(patch);
    CHECK(e.isEmpty()); // already there
    const Image patch2{{flash->sectors[2].addr + 9, QByteArray("patch")}};
    e = prog(patch2);
    CHECK(e.isEmpty() && r.chip->flash.mid(qsizetype(flash->sectors[2].addr - flash->addr), 14) == QByteArray(9, char(0xFF)) + "patch");
    CHECK(r.chip->flash.left(int(flash->sectors[2].addr - flash->addr)) == expect.left(int(flash->sectors[2].addr - flash->addr)));

    // data outside the device, RAM data
    CHECK(prog({{0x90000000, "x"}}).contains("not a memory"));
    CHECK(prog({{flash->end() - 2, "abcd"}}).contains("not a memory"));
    const Image ram{{0x20000800, pattern(700, 9)}};
    e = prog(ram);
    CHECK_MSG(e.isEmpty(), e);
    CHECK(errorOf([&] { CHECK(r.t->read(0x20000800, 700, r.ctx) == ram[0].bytes); }).isEmpty());
    // boot alias
    CHECK(prog({{0x00000000, fw.left(256)}}).isEmpty() && r.chip->flash.left(256) == fw.left(256));

    // full erase, blank check
    CHECK(errorOf([&] { r.t->eraseChip(r.ctx); }).isEmpty() && r.chip->flash == QByteArray(kb * 1024, char(0xFF)));
    CHECK(errorOf([&] { CHECK(r.t->notBlank(flash->sectors, r.ctx).isEmpty()); }).isEmpty());

    // defective cell: must be reported with its address
    r.chip->stuck.insert(flash->addr + 0x123);
    Image bad{{flash->addr, QByteArray(2048, 0x11)}};
    e = prog(bad);
    CHECK_MSG(e.contains(QStringLiteral("0x%1").arg(flash->addr + 0x123, 8, 16, QChar('0')).toUpper().replace("0X", "0x")), e);
    r.chip->stuck.clear();
    CHECK(prog(bad).isEmpty() && r.chip->flash.left(2048) == bad[0].bytes);

    // cancel, then work on
    r.ctx.cancel = true;
    CHECK(prog(img) == "cancelled");
    r.ctx.cancel = false;
    e = prog(img);
    CHECK_MSG(e.isEmpty() && r.chip->flash.left(fw.size()) == fw, e);
    CHECK(!r.ctx.badProgress);

    // lost connection gives an error, no hang; reconnect works
    r.link->unplugged = true;
    CHECK(!r.t->alive());
    CHECK(!prog(img).isEmpty());
    r.link->unplugged = false;
    CHECK(errorOf([&] { r.t->connect(r.ctx); }).isEmpty() && r.t->alive());
    flash = nullptr;
    for (const Region &x : r.t->regions()) if (x.kind == RegionKind::Flash) flash = &x;

    // option bytes
    const uint32_t open = id == 0x410 ? 0xA5 : 0xAA;
    CHECK(rdpValue(*r.t, r.ctx) == open);
    QString opt;
    for (const OptionItem &it : r.t->readOptions(r.ctx)) if (it.name == "nRST_STOP" || it.name == "nRST_STDBY") opt = it.name;
    CHECK(!opt.isEmpty());
    e = errorOf([&] { r.t->writeOptions({{opt, 0}}, r.ctx); });
    CHECK_MSG(e.isEmpty(), e);
    for (const OptionItem &it : r.t->readOptions(r.ctx)) if (it.name == opt) CHECK(it.value == 0);
    CHECK(rdpValue(*r.t, r.ctx) == open && r.chip->flash.left(fw.size()) == fw);
    CHECK(errorOf([&] { r.t->writeOptions({{"NO_SUCH", 1}}, r.ctx); }).contains("no option"));

    // protect -> locked out -> remove protection (erases) -> usable again
    e = errorOf([&] { r.t->writeOptions({{"RDP", 0xBB}}, r.ctx); });
    CHECK_MSG(e.isEmpty() && r.chip->readProtection() == 1 && r.t->info().rdpLevel == 1, e);
    CHECK(prog(img).contains("protected"));
    CHECK(errorOf([&] { r.t->read(flash->addr, 16, r.ctx); }).contains("protected"));
    r.attach();
    e = errorOf([&] { r.t->connect(r.ctx); });
    CHECK_MSG(e.isEmpty() && r.t->info().rdpLevel == 1, e);
    e = errorOf([&] { r.t->removeProtection(r.ctx); });
    CHECK_MSG(e.isEmpty() && r.t->info().rdpLevel == 0 && r.chip->readProtection() == 0, e);
    CHECK(r.chip->flash == QByteArray(kb * 1024, char(0xFF)));
    e = prog(img);
    CHECK_MSG(e.isEmpty() && r.chip->flash.left(fw.size()) == fw, e);

    // core control
    e = errorOf([&] {
        r.t->reset(true);
        CHECK(r.t->isHalted());
        const CoreState s = r.t->coreState();
        CHECK(s.halted && s.regs.size() == CortexTarget::registerNames().size());
        r.t->setRegister("R3", 0x12345678);
        CHECK(r.t->coreState().regs[3].second == 0x12345678);
        r.t->step();
        CHECK(r.t->isHalted());
        r.t->resume();
        CHECK(!r.t->isHalted());
        r.t->run(r.ctx);
        CHECK(!r.t->isHalted());
    });
    CHECK_MSG(e.isEmpty(), e);
}

namespace {
// ----------------------------------------------------------------- models of the system bootloaders

/// Memory of a STM32F407 as its bootloader shows it.
struct BootChip {
    QByteArray flash = QByteArray(1024 * 1024, char(0xFF)), ram = QByteArray(128 * 1024, 0);
    QByteArray option = QByteArray::fromHex("ffaa55000000000000ff0f0000000000");
    bool isProtected = false;
    int resets = 0;
    uint32_t started = 0;
    QByteArray *at(uint32_t a, uint32_t &off, int len) {
        for (auto [base, m] : {std::pair<uint32_t, QByteArray *>{0x08000000, &flash}, {0x20000000, &ram}, {0x1FFFC000, &option}})
            if (a >= base && a - base + uint32_t(len) <= uint32_t(m->size())) { off = a - base; return m; }
        return nullptr;
    }
    static const QVector<Sector> &sectors() {
        static const QVector<Sector> s = [] {
            QVector<Sector> v;
            uint32_t a = 0x08000000;
            for (int i = 0; i < 12; ++i) { const uint32_t n = i < 4 ? 0x4000 : i == 4 ? 0x10000 : 0x20000; v.push_back({a, n, 1, i}); a += n; }
            return v;
        }();
        return s;
    }
    void erase(const Sector &s) { flash.replace(qsizetype(s.addr - 0x08000000), qsizetype(s.size), QByteArray(qsizetype(s.size), char(0xFF))); }
    bool program(uint32_t a, const QByteArray &d) {
        uint32_t o;
        QByteArray *m = at(a, o, int(d.size()));
        if (!m) return false;
        for (int i = 0; i < d.size(); ++i) (*m)[qsizetype(o) + i] = m == &flash ? char((*m)[qsizetype(o) + i] & d[i]) : d[i];
        return true;
    }
};

struct MockUart : ByteStream {
    std::shared_ptr<BootChip> c;
    QByteArray in, out;
    bool synced = false, dead = false;
    explicit MockUart(std::shared_ptr<BootChip> chip) : c(std::move(chip)) {}
    void open() override { in.clear(); out.clear(); }
    void close() override {}
    void discard() override { out.clear(); }
    QByteArray read(int n, int) override { const QByteArray r = out.left(n); out.remove(0, r.size()); return r; }
    void write(const QByteArray &d) override { if (!dead) { in += d; process(); } }
    static bool xorOk(const QByteArray &b) { char x = 0; for (char v : b) x ^= v; return x == 0; }
    static uint32_t addr(const QByteArray &b, int o) { return uint32_t(uint8_t(b[o])) << 24 | uint32_t(uint8_t(b[o + 1])) << 16 | uint32_t(uint8_t(b[o + 2])) << 8 | uint8_t(b[o + 3]); }
    int cmd = -1, phase = 0;
    uint32_t a = 0;
    void ack() { out += char(0x79); }
    void nack() { out += char(0x1F); cmd = -1; }
    void process() {
        for (;;) {
            if (!synced) { if (in.isEmpty()) return; if (in[0] == 0x7F) { synced = true; ack(); } in.remove(0, 1); continue; }
            if (cmd < 0) {
                if (in.size() < 2) return;
                const int k = uint8_t(in[0]);
                const bool ok = uint8_t(in[1]) == uint8_t(~k);
                in.remove(0, 2);
                phase = 0;
                const bool blocked = c->isProtected && (k == 0x11 || k == 0x21 || k == 0x31 || k == 0x44);
                if (!ok || blocked) { nack(); continue; }
                ack();
                if (k == 0x00) { out += QByteArray::fromHex("0b310001021121314463738292"); ack(); }
                else if (k == 0x02) { out += QByteArray::fromHex("010413"); ack(); }
                else if (k == 0x92) { ack(); c->flash.fill(char(0xFF)); c->isProtected = false; ++c->resets; synced = false; in.clear(); return; }
                else cmd = k;
                continue;
            }
            if (cmd == 0x44) {
                if (in.size() < 3) return;
                const int n = uint8_t(in[0]) << 8 | uint8_t(in[1]);
                if (n == 0xFFFF) { in.remove(0, 3); c->flash.fill(char(0xFF)); ack(); cmd = -1; continue; }
                const int len = 2 + 2 * (n + 1) + 1;
                if (in.size() < len) return;
                if (!xorOk(in.left(len))) { in.remove(0, len); nack(); continue; }
                for (int i = 0; i <= n; ++i) c->erase(BootChip::sectors()[uint8_t(in[2 + 2 * i]) << 8 | uint8_t(in[3 + 2 * i])]);
                in.remove(0, len);
                ack();
                cmd = -1;
                continue;
            }
            if (phase == 0) {
                if (in.size() < 5) return;
                a = addr(in, 0);
                uint32_t o;
                const bool ok = xorOk(in.left(5)) && c->at(a, o, 4);
                in.remove(0, 5);
                if (!ok) { nack(); continue; }
                ack();
                phase = 1;
                if (cmd == 0x21) { c->started = a; cmd = -1; dead = true; return; }
                continue;
            }
            uint32_t o;
            if (cmd == 0x11) {
                if (in.size() < 2) return;
                const int n = uint8_t(in[0]) + 1;
                in.remove(0, 2);
                QByteArray *m = c->at(a, o, n);
                if (!m) { nack(); continue; }
                ack();
                out += m->mid(o, n);
                cmd = -1;
            } else {
                if (in.isEmpty()) return;
                const int n = uint8_t(in[0]) + 1;
                if (in.size() < n + 2) return;
                const bool ok = xorOk(in.left(n + 2)) && n % 4 == 0 && c->program(a, in.mid(1, n));
                in.remove(0, n + 2);
                if (!ok) { nack(); continue; }
                ack();
                cmd = -1;
                if (a >= 0x1FFFC000 && a < 0x20000000) { ++c->resets; synced = false; in.clear(); return; }
            }
        }
    }
};

struct MockDfu : DfuPort {
    std::shared_ptr<BootChip> c;
    int state = 2, status = 0, block = 0;
    uint32_t a = 0x08000000;
    QByteArray pending;
    explicit MockDfu(std::shared_ptr<BootChip> chip) : c(std::move(chip)) {}
    void open() override { state = 2; status = 0; }
    void close() override {}
    QStringList altNames() override {
        return {"@Internal Flash  /0x08000000/04*016Kg,01*064Kg,07*128Kg", "@Option Bytes  /0x1FFFC000/01*016 e", "@OTP Memory /0x1FFF7800/01*512 e,01*016 e", "@Device Feature/0xFFFF0000/01*004 e"};
    }
    void selectAlt(int) override {}
    void execute() {
        if (block == 0 && !pending.isEmpty()) {
            uint32_t v = 0;
            for (int i = 1; i < pending.size() && i < 5; ++i) v |= uint32_t(uint8_t(pending[i])) << (8 * (i - 1));
            const int k = uint8_t(pending[0]);
            if (k == 0x21) a = v;
            else if (k == 0x41 && c->isProtected) fail(11);
            else if (k == 0x41 && pending.size() == 1) c->flash.fill(char(0xFF));
            else if (k == 0x41) { for (const Sector &s : BootChip::sectors()) if (v >= s.addr && v < s.end()) c->erase(s); }
            else if (k == 0x92) { c->flash.fill(char(0xFF)); c->isProtected = false; }
        } else if (block >= 2 && (c->isProtected || !c->program(a + uint32_t(block - 2) * 2048, pending))) fail(c->isProtected ? 11 : 8);
    }
    void fail(int s) { state = 10; status = s; }
    int request(bool in, int req, int value, uint8_t *data, int len) override {
        if (req == 3) { // GETSTATUS
            if (state == 3) { state = 4; }
            else if (state == 4) { state = 5; execute(); }
            memset(data, 0, 6);
            data[0] = uint8_t(status);
            data[4] = uint8_t(state);
            return 6;
        }
        if (req == 4) { state = 2; status = 0; return 0; }
        if (req == 6) { state = 2; return 0; }
        if (req == 1 && !in) {
            if (state != 2 && state != 5) throw LinkError("stall");
            if (len == 0) { c->started = a; state = 6; return 0; }
            pending = QByteArray(reinterpret_cast<const char *>(data), len);
            block = value;
            state = 3;
            return len;
        }
        if (req == 2 && in) {
            uint32_t o;
            QByteArray *m = state == 2 || state == 9 ? c->at(a + uint32_t(value - 2) * 2048, o, len) : nullptr;
            if (!m || c->isProtected) { fail(11); throw LinkError("stall"); }
            memcpy(data, m->constData() + o, size_t(len));
            state = 9;
            return len;
        }
        throw LinkError("stall");
    }
};
} // namespace

static void testBootloader(const char *name, const std::function<std::unique_ptr<BootLink>(std::shared_ptr<BootChip>)> &make) {
    std::printf("[bootloader] %s\n", name);
    auto chip = std::make_shared<BootChip>();
    LogContext ctx;
    BootTarget t(make(chip), 0x413);
    QString e = errorOf([&] { t.connect(ctx); });
    CHECK_MSG(e.isEmpty() && t.info().deviceId == 0x413 && t.info().flashKb == 1024 && t.info().rdpLevel == 0, e + ctx.lines.join("; "));
    const Image img{{0x08000000, pattern(40000, 3)}, {0x08020003, pattern(777, 4)}};
    chip->flash.fill(0); // everything must be erased first
    ProgramResult res;
    e = errorOf([&] { res = t.program(img, {}, ctx); });
    CHECK_MSG(e.isEmpty() && res.erased == 4, e);
    CHECK(chip->flash.left(40000) == img[0].bytes && chip->flash.mid(0x20003, 777) == img[1].bytes && chip->flash[0x20002] == char(0xFF));
    CHECK(chip->flash.mid(0x10000, 0x10000) == QByteArray(0x10000, 0)); // untouched sector
    CHECK(errorOf([&] { CHECK(t.verify(img, ctx).isEmpty()); }).isEmpty());
    CHECK(errorOf([&] { CHECK(t.read(0x08000000, 40000, ctx) == img[0].bytes); }).isEmpty());
    CHECK(t.alive());
    e = errorOf([&] { t.eraseChip(ctx); });
    CHECK_MSG(e.isEmpty() && chip->flash == QByteArray(1024 * 1024, char(0xFF)), e);
    CHECK(!errorOf([&] { t.read(0x30000000, 4, ctx); }).isEmpty());   // forbidden address: an error, and the link stays usable
    CHECK(errorOf([&] { t.program(img, {}, ctx); }).isEmpty());
    chip->isProtected = true;
    e = errorOf([&] { t.connect(ctx); });
    CHECK_MSG(e.isEmpty() && t.info().rdpLevel == 1, e);
    CHECK(errorOf([&] { t.program(img, {}, ctx); }).contains("protected"));
    e = errorOf([&] { t.removeProtection(ctx); });
    CHECK_MSG(e.isEmpty() && t.info().rdpLevel == 0 && !chip->isProtected, e);
    CHECK(errorOf([&] { t.program(img, {}, ctx); t.run(ctx); }).isEmpty() && chip->started == 0x08000000);
    CHECK(!ctx.badProgress);
}

static void testHelpers() {
    std::printf("[job helpers and trace decoder]\n");
    ItmDecoder d;
    QByteArray text, other;
    // sync, "Hi" on port 0 (1-byte packets), "ABCD" on port 1 (4 bytes), timestamp, overflow, hardware packet, "!"
    const QByteArray raw = QByteArray::fromHex("0000000000800148016 90b41424344c08101701701020304 0121").replace(" ", "");
    for (char c : raw) for (const auto &x : d.feed(QByteArray(1, c))) (x.port == 0 ? text : other) += x.data;
    CHECK_MSG(text == "Hi!" && other == "ABCD" && d.overflows() == 1, QString::fromLatin1(text + '|' + other));

    CHECK(ProgramJob::parseOptions("RDP = 0xBB, BOR_LEV=2") == (OptionChanges{{"RDP", 0xBB}, {"BOR_LEV", 2}}));
    CHECK(!errorOf([] { ProgramJob::parseOptions("RDP"); }).isEmpty());
    ProgramJob j;
    j.optionBytes = ProgramJob::parseOptions("RDP=0xBB");
    CHECK(j.irreversible().isEmpty());
    j.optionBytes = ProgramJob::parseOptions("RDP=0xCC");
    CHECK(!j.irreversible().isEmpty());
    SerialNumber s;
    s.next = 0x1234;
    CHECK(s.encode() == QByteArray::fromHex("34120000"));
    s.format = SerialNumber::BigEndian;
    CHECK(s.encode() == QByteArray::fromHex("00001234"));
    s.format = SerialNumber::Text;
    s.bytes = 6;
    CHECK(s.encode() == "004660");
    s.bytes = 3;
    CHECK(!errorOf([&] { s.encode(); }).isEmpty());

    // whole job on the simulated F407: program, option bytes, start
    Rig r(0x413, 1024, SimChip::modelFor(0x413));
    const QString e = errorOf([&] {
        r.t->connect(r.ctx);
        ProgramJob p;
        FirmwareFile a, b;
        a.image = {{0x08000000, pattern(20000, 1)}};
        b.image = {{0x08000100, pattern(16, 9)}};
        p.addFiles({a, b});
        p.optionBytes = {{"BOR_LEV", 1}};
        p.execute(*r.t, r.ctx);
        CHECK(r.chip->flash.mid(0x100, 16) == b.image[0].bytes && r.chip->flash.mid(0x110, 50) == a.image[0].bytes.mid(0x110, 50));
        bool set = false;
        for (const OptionItem &i : r.t->readOptions(r.ctx)) set |= i.name == "BOR_LEV" && i.value == 1;
        CHECK(set);
    });
    CHECK_MSG(e.isEmpty(), e);
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (!Database::instance().isAvailable()) { std::printf("STM32 device files not found, tests skipped\n"); return 0; }
    const bool verbose = app.arguments().contains("-v");
    // "part/parts" runs a share of the device list, so several processes can work at the same time.
    int part = 0, parts = 1;
    for (const QString &a : app.arguments().mid(1))
        if (a.contains('/')) { part = a.section('/', 0, 0).toInt(); parts = std::max(1, a.section('/', 1).toInt()); }
    testAllDevices(verbose, part, parts);
    if (part == 0) { testFamily(0x410, 128); testFamily(0x413, 1024); testFamily(0x468, 128); }
    if (part == parts - 1) {
        testHelpers();
        testBootloader("UART", [](std::shared_ptr<BootChip> c) { return std::make_unique<UartBoot>(std::make_unique<MockUart>(c), "COM9", 115200, BootLines::None); });
        testBootloader("USB DFU", [](std::shared_ptr<BootChip> c) { return std::make_unique<DfuBoot>(std::make_unique<MockDfu>(c), "mock"); });
    }
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
