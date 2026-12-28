// Headless tests: file formats and the STM8 programming algorithms against the simulator.
#include "core/HexFile.h"
#include "core/MemoryArea.h"
#include "core/OptionBytes.h"
#include "hw/Simulator.h"
#include "hw/Stm8Target.h"
#include <QElapsedTimer>
#include <cstdio>
#include <functional>

using namespace ast;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) ++g_pass;                                                            \
        else { ++g_fail; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static void test(const char *name, const std::function<void()> &fn) {
    std::printf("[test] %s\n", name);
    try {
        fn();
    } catch (const std::exception &e) {
        ++g_fail;
        std::printf("  EXCEPTION %s\n", e.what());
    }
}

int main() {
    test("Large image parsing: overlaps, order, speed", [] {
        QByteArray big(3 * 1024 * 1024, 0);
        for (int i = 0; i < big.size(); ++i) big[i] = char(i * 31 + (i >> 9));
        const QByteArray hex = HexFile::writeIntelHex({{0x08000000, big}}), srec = HexFile::writeSRecord({{0x08000000, big}});
        QElapsedTimer t;
        t.start();
        const Image a = HexFile::parseIntelHex(hex), b = HexFile::parseSRecord(srec);
        CHECK(t.elapsed() < 3000);
        CHECK(a.size() == 1 && a[0].addr == 0x08000000 && a[0].bytes == big);
        CHECK(b.size() == 1 && b[0].bytes == big);
        // later chunks win, whatever their order; gaps stay gaps
        const Image n = HexFile::normalize({{0x100, "aaaaaaaa"}, {0x200, "zz"}, {0x0FE, "bbbb"}, {0x106, "cccc"}, {0x102, "d"}, {0x300, ""}});
        CHECK(n.size() == 2 && n[0].addr == 0xFE && n[0].bytes == "bbbbdaaacccc" && n[1].addr == 0x200 && n[1].bytes == "zz");
        bool bad = false;
        try { HexFile::normalize({{0xFFFFFFFE, "1234"}}); } catch (const FormatError &) { bad = true; }
        CHECK(bad);
        bad = false;
        try { HexFile::parseIntelHex(":00000004FC\n"); } catch (const FormatError &) { bad = true; }
        CHECK(bad); // address record without an address
    });
    test("Intel HEX round trip with extended addresses", [] {
        Image img;
        QByteArray a(300, 0); for (int i = 0; i < a.size(); ++i) a[i] = char(i * 7);
        img.push_back({0x8000, a});
        img.push_back({0x1FFF0, QByteArray(40, char(0x5A))}); // crosses 64K boundary
        QByteArray txt = HexFile::writeIntelHex(img);
        Image back = HexFile::parseIntelHex(txt);
        CHECK(back.size() == 2);
        CHECK(back[0].addr == 0x8000 && back[0].bytes == a);
        CHECK(back[1].addr == 0x1FFF0 && back[1].bytes.size() == 40);
    });
    test("S-record round trip (S2 for >64K)", [] {
        Image img;
        img.push_back({0x4000, QByteArray("EEPROM data")});
        img.push_back({0x18000, QByteArray(100, char(0xC3))});
        QByteArray txt = HexFile::writeSRecord(img);
        CHECK(txt.contains("\nS2"));
        Image back = HexFile::parseSRecord(txt);
        CHECK(back.size() == 2 && back[0].bytes == QByteArray("EEPROM data") && back[1].addr == 0x18000);
    });
    test("Checksum errors are reported with line numbers", [] {
        bool thrown = false;
        try { HexFile::parseIntelHex(":0100000001FF\n"); } catch (const FormatError &e) { thrown = e.line == 1; }
        CHECK(thrown);
    });
    test("Overlapping records: later wins", [] {
        Image n = HexFile::normalize({{0x10, QByteArray("AAAA")}, {0x12, QByteArray("BB")}});
        CHECK(n.size() == 1 && n[0].bytes == QByteArray("AABB"));
    });
    test("CRC32 known vector", [] { CHECK(HexFile::crc32("123456789") == 0xCBF43926u); });

    test("Option byte complements", [] {
        const Device *d = Devices::find("STM8S103F3");
        const auto &spec = OptionBytes::spec(d->optionLayout);
        QByteArray o = spec.defaults(d->option);
        CHECK(o.size() == 11 && uint8_t(o[2]) == 0xFF);
        for (const auto &f : spec.fields) if (f.name == "IWDG_HW") f.set(o, d->option.start, 1);
        CHECK(!spec.invalidComplements(o, d->option.start).isEmpty());
        spec.fixComplements(o, d->option.start);
        CHECK(spec.invalidComplements(o, d->option.start).isEmpty());
        CHECK(uint8_t(o[5]) == 0x04 && uint8_t(o[6]) == 0xFB);
    });

    for (const char *name : {"STM8S103F3", "STM8S105K6", "STM8S207RB", "STM8L152C6"}) {
        test(QStringLiteral("Simulator program/verify/erase on %1").arg(name).toUtf8().constData(), [name] {
            SimulatedLink::resetAll();
            const Device *d = Devices::find(name);
            SilentContext ctx;
            SimulatedLink link(*d, 0);
            link.connect(false, ctx);
            Stm8Target t(link, *d, ctx);

            MemoryArea flash; flash.reset(AreaKind::Program, d->flash);
            for (int i = 0; i < 1000; ++i) flash.setByte(100 + i, uint8_t(i * 13 + 1));
            flash.setByte(flash.size() - 1, 0xEE); // last byte of flash
            t.program(flash);
            CHECK(t.verify(flash, nullptr) == 0);

            MemoryArea ee; ee.reset(AreaKind::Data, d->eeprom);
            for (int i = 0; i < 70; ++i) ee.setByte(i, uint8_t(0xA0 + i));
            t.program(ee);
            CHECK(t.verify(ee, nullptr) == 0);

            // corrupt expectation -> verify must fail
            flash.setByte(500, uint8_t(flash.data[500]) ^ 0xFF);
            CHECK(t.verify(flash, nullptr) == 1);

            t.erase(AreaKind::Data);
            uint32_t dirty = 0;
            CHECK(t.blankCheck(AreaKind::Data, &dirty, nullptr));
            CHECK(!t.blankCheck(AreaKind::Program, &dirty, nullptr) && d->flash.contains(dirty));

            // option bytes
            const auto &spec = OptionBytes::spec(d->optionLayout);
            QByteArray opt = t.read(AreaKind::Option);
            for (const auto &f : spec.fields) if (f.name == "WWDG_HALT") f.set(opt, d->option.start, 1);
            spec.fixComplements(opt, d->option.start);
            t.programOptions(opt, false);
            MemoryArea oa; oa.reset(AreaKind::Option, d->option);
            oa.setFromDevice(opt);
            CHECK(t.verify(oa, nullptr) == 0);

            // read-out protection: refuse without consent, then protect and remove
            QByteArray prot = opt; prot[0] = char(OptionBytes::ropProtectedValue(*d));
            bool refused = false;
            try { t.programOptions(prot, false); } catch (const LinkError &) { refused = true; }
            CHECK(refused);
            t.programOptions(prot, true);
            CHECK(t.isReadoutProtected());
            t.removeProtection();
            CHECK(!t.isReadoutProtected());
            CHECK(t.blankCheck(AreaKind::Program, &dirty, nullptr)); // mass erased
        });
    }

    for (const char *name : {"STM8S105K6", "STM8L151G6"}) {
        test(QStringLiteral("Read-out protection: refuse, then unlock automatically and program (%1)").arg(name).toLocal8Bit().constData(), [name] {
            SimulatedLink::resetAll();
            const Device *d = Devices::find(name);
            SilentContext ctx;
            SimulatedLink link(*d, 0);
            link.connect(false, ctx);
            Stm8Target t(link, *d, ctx);
            MemoryArea flash; flash.reset(AreaKind::Program, d->flash);
            for (int i = 0; i < 256; ++i) flash.setByte(i, uint8_t(i ^ 0x3C));
            t.program(flash);
            QByteArray prot = t.read(AreaKind::Option);
            prot[0] = char(OptionBytes::ropProtectedValue(*d));
            t.programOptions(prot, true);
            CHECK(t.isReadoutProtected());
            CHECK(t.verify(flash, nullptr) > 0); // content is hidden while protected
            bool refused = false;
            try { t.ensureUnprotected(false); } catch (const ProtectedError &) { refused = true; }
            CHECK(refused);
            CHECK(t.isReadoutProtected()); // refusing changed nothing
            CHECK(t.ensureUnprotected(true));
            CHECK(!t.isReadoutProtected());
            uint32_t dirty = 0;
            CHECK(t.blankCheck(AreaKind::Program, &dirty, nullptr)); // mass erased
            t.program(flash);
            CHECK(t.verify(flash, nullptr) == 0);
            CHECK(!t.ensureUnprotected(false)); // nothing to do any more
            // keep the original protection: write the ROP byte back, active after reset
            t.writeRopByte(uint8_t(prot[0]));
            CHECK(t.readRopByte() == uint8_t(prot[0]));
            link.disconnect(true);
            link.connect(false, ctx);
            CHECK(t.isReadoutProtected());
            t.writeRopByte(uint8_t(prot[0])); // already that value: no-op, no error
        });
    }

    test("Verify reports every differing range (no early stop)", [] {
        SimulatedLink::resetAll();
        const Device *d = Devices::find("STM8S105K6");
        SilentContext ctx;
        SimulatedLink link(*d, 0);
        link.connect(false, ctx);
        Stm8Target t(link, *d, ctx);
        // three defective cells: two adjacent (one range) + one far away
        SimulatedLink::setStuckAddresses({0x8010, 0x8011, 0x9000});
        MemoryArea flash; flash.reset(AreaKind::Program, d->flash);
        for (int i = 0; i < 0x1100; ++i) flash.setByte(i, uint8_t(0xA5 ^ i));
        t.program(flash);   // programming itself succeeds
        QByteArray dev;
        CHECK(t.verify(flash, &dev) == 3);
        const auto ranges = Stm8Target::diffRanges(flash, dev);
        CHECK(ranges.size() == 2);
        CHECK(ranges.size() == 2 && ranges[0].start == 0x8010 && ranges[0].size == 2);
        CHECK(ranges.size() == 2 && ranges[1].start == 0x9000 && ranges[1].size == 1);
        // the next area is still fully usable after a flash difference
        MemoryArea ee; ee.reset(AreaKind::Data, d->eeprom);
        ee.setByte(3, 0x42);
        t.program(ee);
        CHECK(t.verify(ee, nullptr) == 0);
        SimulatedLink::setStuckAddresses({});
    });

    test("Write to UBC-protected page is rejected", [] {
        SimulatedLink::resetAll();
        const Device *d = Devices::find("STM8S003F3");
        SilentContext ctx;
        SimulatedLink link(*d, 0);
        link.connect(false, ctx);
        Stm8Target t(link, *d, ctx);
        QByteArray opt = t.read(AreaKind::Option);
        opt[1] = 0x02; // 2 UBC pages
        OptionBytes::spec(d->optionLayout).fixComplements(opt, d->option.start);
        t.programOptions(opt, false);
        MemoryArea flash; flash.reset(AreaKind::Program, d->flash);
        flash.setByte(0, 0x82);
        bool rejected = false;
        try { t.program(flash); } catch (const LinkError &) { rejected = true; }
        CHECK(rejected);
    });

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
