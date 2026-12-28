#include "UsbDevice.h"
#include <QRegularExpression>
#include <QSet>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <initguid.h>

// ST-LINK WinUSB device interface GUID (registered by ST's stlink_winusb driver package)
DEFINE_GUID(GUID_ST_STLINK_WINUSB, 0xDBCE1CD9, 0xA320, 0x4B51, 0xA3, 0x65, 0xA0, 0xC3, 0xF3, 0xC5, 0xFB, 0x29);
// Generic USB device interface (works for non-composite devices bound to WinUSB)
DEFINE_GUID(GUID_USB_DEVICE_IFACE, 0xA5DCBF10, 0x6530, 0x11D2, 0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED);
#endif

namespace ast {

struct UsbDevice::Impl {
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
    WINUSB_INTERFACE_HANDLE usb = nullptr;
#endif
};

UsbDevice::UsbDevice() : d(new Impl) {}
UsbDevice::~UsbDevice() {
    close();
    delete d;
}

#ifdef _WIN32

static QString winError(DWORD code) {
    wchar_t *buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    QString s = buf ? QString::fromWCharArray(buf).trimmed() : QStringLiteral("error %1").arg(code);
    if (buf) LocalFree(buf);
    return s + QStringLiteral(" (%1)").arg(code);
}

static void enumerateGuid(const GUID &guid, uint16_t vid, const QList<uint16_t> &pids, QList<UsbDeviceInfo> &out,
                          QSet<QString> &seen) {
    HDEVINFO info = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info == INVALID_HANDLE_VALUE) return;
    static const QRegularExpression re(QStringLiteral("vid_([0-9a-f]{4})&pid_([0-9a-f]{4})(?:&mi_[0-9a-f]{2})?#([^#]+)#"),
                                       QRegularExpression::CaseInsensitiveOption);
    SP_DEVICE_INTERFACE_DATA ifd{};
    ifd.cbSize = sizeof(ifd);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(info, nullptr, &guid, i, &ifd); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(info, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        QByteArray buf(int(need), 0);
        auto *det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(info, &ifd, det, need, nullptr, nullptr)) continue;
        const QString path = QString::fromWCharArray(det->DevicePath);
        auto m = re.match(path);
        if (!m.hasMatch()) continue;
        uint16_t v = uint16_t(m.captured(1).toUInt(nullptr, 16));
        uint16_t p = uint16_t(m.captured(2).toUInt(nullptr, 16));
        if (v != vid || (!pids.isEmpty() && !pids.contains(p))) continue;
        const QString serial = m.captured(3);
        const QString key = QStringLiteral("%1:%2:%3").arg(v).arg(p).arg(serial.toLower());
        if (seen.contains(key)) continue;
        seen.insert(key);
        out.push_back({path, v, p, serial});
    }
    SetupDiDestroyDeviceInfoList(info);
}

QList<UsbDeviceInfo> UsbDevice::enumerate(uint16_t vid, const QList<uint16_t> &pids) {
    QList<UsbDeviceInfo> out;
    QSet<QString> seen;
    enumerateGuid(GUID_ST_STLINK_WINUSB, vid, pids, out, seen);
    enumerateGuid(GUID_USB_DEVICE_IFACE, vid, pids, out, seen);
    return out;
}

bool UsbDevice::open(const QString &path, QString *error) {
    close();
    d->file = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (d->file == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (error) *error = (e == ERROR_ACCESS_DENIED ? QStringLiteral("Probe is in use by another application. ") : QString()) + winError(e);
        return false;
    }
    if (!WinUsb_Initialize(d->file, &d->usb)) {
        DWORD e = GetLastError();
        CloseHandle(d->file);
        d->file = INVALID_HANDLE_VALUE;
        d->usb = nullptr;
        if (error)
            *error = QStringLiteral("WinUSB could not open the probe (%1). Install the ST-LINK USB driver "
                                    "(or bind WinUSB with Zadig).").arg(winError(e));
        return false;
    }
    // Discover bulk endpoints: IN 0x81 is the command/data endpoint on every ST-LINK.
    USB_INTERFACE_DESCRIPTOR ifd{};
    if (WinUsb_QueryInterfaceSettings(d->usb, 0, &ifd)) {
        uint8_t firstOut = 0;
        for (UCHAR i = 0; i < ifd.bNumEndpoints; ++i) {
            WINUSB_PIPE_INFORMATION pipe{};
            if (!WinUsb_QueryPipe(d->usb, 0, i, &pipe) || pipe.PipeType != UsbdPipeTypeBulk) continue;
            if (!(pipe.PipeId & 0x80) && !firstOut) firstOut = pipe.PipeId;
        }
        if (firstOut) m_epOut = firstOut;
    }
    for (uint8_t ep : {m_epOut, m_epIn}) {
        ULONG timeout = 2000;
        WinUsb_SetPipePolicy(d->usb, ep, PIPE_TRANSFER_TIMEOUT, sizeof(timeout), &timeout);
        WinUsb_FlushPipe(d->usb, ep);
    }
    return true;
}

QString UsbDevice::describePipes() {
    if (!d->usb) return QStringLiteral("not open");
    QStringList out;
    USB_INTERFACE_DESCRIPTOR ifd{};
    if (!WinUsb_QueryInterfaceSettings(d->usb, 0, &ifd)) return QStringLiteral("QueryInterfaceSettings failed: ") + winError(GetLastError());
    out << QStringLiteral("interface %1 class %2 endpoints %3").arg(ifd.bInterfaceNumber).arg(ifd.bInterfaceClass).arg(ifd.bNumEndpoints);
    for (UCHAR i = 0; i < ifd.bNumEndpoints; ++i) {
        WINUSB_PIPE_INFORMATION pipe{};
        if (!WinUsb_QueryPipe(d->usb, 0, i, &pipe)) continue;
        static const char *types[] = {"control", "iso", "bulk", "interrupt"};
        out << QStringLiteral("  pipe 0x%1 %2 max %3").arg(pipe.PipeId, 2, 16, QChar('0')).arg(types[pipe.PipeType & 3]).arg(pipe.MaximumPacketSize);
    }
    out << QStringLiteral("  using OUT 0x%1 IN 0x%2").arg(m_epOut, 2, 16, QChar('0')).arg(m_epIn, 2, 16, QChar('0'));
    return out.join('\n');
}

bool UsbDevice::resetPipe(uint8_t ep) {
    if (!d->usb) return false;
    WinUsb_AbortPipe(d->usb, ep);
    return WinUsb_ResetPipe(d->usb, ep);
}

void UsbDevice::close() {
    if (d->usb) { WinUsb_Free(d->usb); d->usb = nullptr; }
    if (d->file != INVALID_HANDLE_VALUE) { CloseHandle(d->file); d->file = INVALID_HANDLE_VALUE; }
}

bool UsbDevice::isOpen() const { return d->usb != nullptr; }

int UsbDevice::bulkWrite(uint8_t ep, const uint8_t *data, int len, int timeoutMs) {
    if (!d->usb) { m_lastError = QStringLiteral("device not open"); return -1; }
    ULONG t = ULONG(timeoutMs);
    WinUsb_SetPipePolicy(d->usb, ep, PIPE_TRANSFER_TIMEOUT, sizeof(t), &t);
    ULONG done = 0;
    if (!WinUsb_WritePipe(d->usb, ep, const_cast<PUCHAR>(data), ULONG(len), &done, nullptr)) {
        m_lastError = winError(GetLastError());
        return -1;
    }
    return int(done);
}

int UsbDevice::bulkRead(uint8_t ep, uint8_t *data, int len, int timeoutMs) {
    if (!d->usb) { m_lastError = QStringLiteral("device not open"); return -1; }
    ULONG t = ULONG(timeoutMs);
    WinUsb_SetPipePolicy(d->usb, ep, PIPE_TRANSFER_TIMEOUT, sizeof(t), &t);
    ULONG done = 0;
    if (!WinUsb_ReadPipe(d->usb, ep, data, ULONG(len), &done, nullptr)) {
        m_lastError = winError(GetLastError());
        return -1;
    }
    return int(done);
}

int UsbDevice::control(uint8_t requestType, uint8_t request, uint16_t value, uint16_t index, uint8_t *data, int len, int timeoutMs) {
    if (!d->usb) { m_lastError = QStringLiteral("device not open"); return -1; }
    ULONG t = ULONG(timeoutMs);
    WinUsb_SetPipePolicy(d->usb, 0, PIPE_TRANSFER_TIMEOUT, sizeof(t), &t);
    WINUSB_SETUP_PACKET setup{};
    setup.RequestType = requestType;
    setup.Request = request;
    setup.Value = value;
    setup.Index = index;
    setup.Length = USHORT(len);
    ULONG done = 0;
    if (!WinUsb_ControlTransfer(d->usb, setup, data, ULONG(len), &done, nullptr)) {
        m_lastError = winError(GetLastError());
        return -1;
    }
    return int(done);
}

QStringList UsbDevice::alternateSettingNames() {
    QStringList out;
    if (!d->usb) return out;
    USB_INTERFACE_DESCRIPTOR ifd{};
    for (UCHAR alt = 0; WinUsb_QueryInterfaceSettings(d->usb, alt, &ifd); ++alt) {
        uint8_t buf[512];
        ULONG n = 0;
        QString name;
        if (ifd.iInterface && WinUsb_GetDescriptor(d->usb, USB_STRING_DESCRIPTOR_TYPE, ifd.iInterface, 0x0409, buf, sizeof buf, &n) && n > 2)
            name = QString::fromUtf16(reinterpret_cast<const char16_t *>(buf + 2), qsizetype(n - 2) / 2);
        out << name;
        if (alt == 31) break;
    }
    return out;
}

bool UsbDevice::selectAlternateSetting(int alt) {
    if (d->usb && WinUsb_SetCurrentAlternateSetting(d->usb, UCHAR(alt))) return true;
    m_lastError = winError(GetLastError());
    return false;
}

QByteArray UsbDevice::configurationDescriptor() {
    QByteArray b(1024, 0);
    ULONG n = 0;
    if (!d->usb || !WinUsb_GetDescriptor(d->usb, USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0, reinterpret_cast<PUCHAR>(b.data()), ULONG(b.size()), &n)) return {};
    b.resize(qsizetype(n));
    return b;
}

#else // ---------------------------------------------------------------- non-Windows stub

QList<UsbDeviceInfo> UsbDevice::enumerate(uint16_t, const QList<uint16_t> &) { return {}; }
bool UsbDevice::open(const QString &, QString *error) {
    if (error) *error = QStringLiteral("USB backend not implemented on this platform");
    return false;
}
void UsbDevice::close() {}
bool UsbDevice::isOpen() const { return false; }
QString UsbDevice::describePipes() { return QStringLiteral("unsupported"); }
bool UsbDevice::resetPipe(uint8_t) { return false; }
int UsbDevice::bulkWrite(uint8_t, const uint8_t *, int, int) { return -1; }
int UsbDevice::bulkRead(uint8_t, uint8_t *, int, int) { return -1; }
int UsbDevice::control(uint8_t, uint8_t, uint16_t, uint16_t, uint8_t *, int, int) { return -1; }
QStringList UsbDevice::alternateSettingNames() { return {}; }
bool UsbDevice::selectAlternateSetting(int) { return false; }
QByteArray UsbDevice::configurationDescriptor() { return {}; }

#endif

} // namespace ast
