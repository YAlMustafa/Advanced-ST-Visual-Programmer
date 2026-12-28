#include "JLinkDebug.h"
#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QSettings>
#include <QThread>
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace ast::stm32 {

struct JLinkDebug::Api {
    QLibrary lib;
    // Exported functions (cdecl). Negative results are errors.
    const char *(*open)() = nullptr;
    void (*close)() = nullptr;
    int (*selectBySn)(uint32_t) = nullptr;
    int (*tifSelect)(int) = nullptr;
    void (*setSpeed)(uint32_t) = nullptr;
    int (*exec)(const char *, char *, int) = nullptr;
    int (*connect)() = nullptr;
    int (*readMem)(uint32_t, uint32_t, void *, uint32_t) = nullptr;
    int (*writeMem)(uint32_t, uint32_t, const void *, uint32_t) = nullptr;
    void (*setReset)() = nullptr;
    void (*clrReset)() = nullptr;
    int (*hwVersion)() = nullptr;
    int (*csConfigure)(const char *) = nullptr;
    int (*csRead)(uint8_t, uint8_t, uint32_t *) = nullptr;
    int (*csWrite)(uint8_t, uint8_t, uint32_t) = nullptr;
};

QString JLinkDebug::libraryPath() {
#ifdef _WIN32
    QStringList dirs;
    for (const char *root : {"HKEY_CURRENT_USER\\Software\\SEGGER\\J-Link", "HKEY_LOCAL_MACHINE\\SOFTWARE\\SEGGER\\J-Link"})
        dirs << QSettings(QString::fromLatin1(root), QSettings::NativeFormat).value("InstallPath").toString();
    for (const char *v : {"ProgramFiles", "ProgramW6432"}) {
        const QString pf = qEnvironmentVariable(v);
        if (pf.isEmpty()) continue;
        dirs << pf + "/SEGGER/JLink" << pf + "/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin";
    }
    for (const QString &d : std::as_const(dirs))
        if (!d.isEmpty() && QFileInfo::exists(d + "/JLink_x64.dll")) return QDir::cleanPath(d + "/JLink_x64.dll");
#endif
    return {};
}

JLinkDebug::JLinkDebug(quint32 serial) : m_serial(serial) {}
JLinkDebug::~JLinkDebug() { if (m_open && m_api) m_api->close(); }

void JLinkDebug::exec(const char *cmd) {
    char err[256] = {};
    m_api->exec(cmd, err, sizeof err);
}

void JLinkDebug::openProbe(OpContext &) {
    if (m_open) return;
    if (!m_api) {
        const QString path = libraryPath();
        if (path.isEmpty()) throw LinkError(QStringLiteral("The J-Link library was not found. Install SEGGER's J-Link Software package."));
        auto api = std::make_unique<Api>();
        api->lib.setFileName(path);
        if (!api->lib.load()) throw LinkError(QStringLiteral("Cannot load %1: %2").arg(path, api->lib.errorString()));
        bool ok = true;
        auto get = [&](auto &fn, const char *name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(api->lib.resolve(name));
            ok = ok && fn;
        };
        get(api->open, "JLINKARM_Open");
        get(api->close, "JLINKARM_Close");
        get(api->selectBySn, "JLINKARM_EMU_SelectByUSBSN");
        get(api->tifSelect, "JLINKARM_TIF_Select");
        get(api->setSpeed, "JLINKARM_SetSpeed");
        get(api->exec, "JLINKARM_ExecCommand");
        get(api->connect, "JLINKARM_Connect");
        get(api->readMem, "JLINKARM_ReadMemEx");
        get(api->writeMem, "JLINKARM_WriteMemEx");
        get(api->setReset, "JLINKARM_SetRESET");
        get(api->clrReset, "JLINKARM_ClrRESET");
        get(api->hwVersion, "JLINKARM_GetHardwareVersion");
        get(api->csConfigure, "JLINKARM_CORESIGHT_Configure");
        get(api->csRead, "JLINKARM_CORESIGHT_ReadAPDPReg");
        get(api->csWrite, "JLINKARM_CORESIGHT_WriteAPDPReg");
        if (!ok) throw LinkError(QStringLiteral("The J-Link library %1 has an unexpected interface").arg(path));
        m_api = std::move(api);
    }
    if (m_serial && m_api->selectBySn(m_serial) < 0) throw LinkError(QStringLiteral("The J-Link %1 is not connected").arg(m_serial));
    if (const char *err = m_api->open()) throw LinkError(QStringLiteral("J-Link: %1").arg(QString::fromLatin1(err)));
    m_open = true;
    exec("SuppressControlPanel");
    exec("DisableInfoWinFlashDL");
    exec("DisableAutoUpdateFW");
}

ProbeStatus JLinkDebug::status() {
    const int v = m_open ? m_api->hwVersion() : 0;
    return {QStringLiteral("J-Link"), v ? QStringLiteral("V%1.%2").arg(v / 10000 % 100).arg(v / 100 % 100, 2, 10, QChar('0')) : QString(), -1};
}

int JLinkDebug::enter(DebugPort port, int freqKHz) {
    m_core = false;
    m_api->tifSelect(port == DebugPort::Swd ? 1 : 0);
    m_api->setSpeed(uint32_t(freqKHz));
    if (m_api->csConfigure("") < 0) throw LinkError(QStringLiteral("no target answers"));
    // Power up the debug domain, then wait until it is acknowledged.
    m_api->csWrite(1, 0, 0x50000000);
    uint32_t v = 0;
    for (int i = 0; i < 50; ++i) {
        if (m_api->csRead(1, 0, &v) >= 0 && (v >> 28) == 0xF) return freqKHz;
        QThread::msleep(2);
    }
    throw LinkError(QStringLiteral("no target answers"));
}

void JLinkDebug::leave() { m_core = false; }

void JLinkDebug::setNrst(bool asserted) { asserted ? m_api->setReset() : m_api->clrReset(); }

uint32_t JLinkDebug::idcode() {
    uint32_t v = 0;
    m_api->csRead(0, 0, &v);
    return v;
}

void JLinkDebug::selectAp(int ap) {
    // Find the core type with plain access port operations, then let the library use its fast path.
    m_ap = ap;
    m_core = false;
    uint32_t cpuid = 0;
    if (m_api->csWrite(2, 0, uint32_t(ap) << 24) < 0 || m_api->csWrite(0, 1, 0x23000052) < 0 || m_api->csWrite(1, 1, 0xE000ED00) < 0 ||
        m_api->csRead(3, 1, &cpuid) < 0 || m_api->csRead(3, 0, &cpuid) < 0)
        throw LinkError(QStringLiteral("access port %1 does not answer").arg(ap));
    const char *core = nullptr;
    switch (cpuid >> 4 & 0xFFF) {
    case 0xC20: core = "Cortex-M0"; break;
    case 0xC60: core = "Cortex-M0+"; break;
    case 0xC23: core = "Cortex-M3"; break;
    case 0xC24: core = "Cortex-M4"; break;
    case 0xC27: core = "Cortex-M7"; break;
    case 0xD21: core = "Cortex-M33"; break;
    case 0xD22: core = "Cortex-M55"; break;
    case 0xD23: core = "Cortex-M85"; break;
    }
    if (!core) throw LinkError(QStringLiteral("no Cortex-M core answers"));
    exec(QByteArray("device = ").append(core).constData());
    exec(QByteArray("CORESIGHT_SetIndexAHBAPToUse = ").append(QByteArray::number(ap)).constData());
    connectCore();
}

void JLinkDebug::connectCore() {
    if (m_api->connect() < 0) throw LinkError(QStringLiteral("the J-Link cannot connect to the core"));
    m_core = true;
}

void JLinkDebug::readMem(uint32_t addr, uint8_t *buf, int len) {
    if (!m_core) throw LinkError(QStringLiteral("not connected"));
    const uint32_t width = !(addr & 3) && !(len & 3) ? 4 : 0; // 0 = the library chooses
    if (m_api->readMem(addr, uint32_t(len), buf, width) < 0) throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(addr, 8, 16, QChar('0')));
}

void JLinkDebug::writeMem(uint32_t addr, const uint8_t *buf, int len) {
    if (!m_core) throw LinkError(QStringLiteral("not connected"));
    const uint32_t width = !(addr & 3) && !(len & 3) ? 4 : 0;
    if (m_api->writeMem(addr, uint32_t(len), buf, width) < 0) throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(addr, 8, 16, QChar('0')));
}

uint16_t JLinkDebug::read16(uint32_t addr) {
    uint16_t v = 0;
    if (!m_core || m_api->readMem(addr, 2, &v, 2) < 0) throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(addr, 8, 16, QChar('0')));
    return v;
}

void JLinkDebug::write16(uint32_t addr, uint16_t v) {
    if (!m_core || m_api->writeMem(addr, 2, &v, 2) < 0) throw LinkError(QStringLiteral("Memory access failed at 0x%1").arg(addr, 8, 16, QChar('0')));
}

} // namespace ast::stm32
