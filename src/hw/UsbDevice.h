#pragma once
#include <QList>
#include <QString>
#include <cstdint>

namespace ast {

struct UsbDeviceInfo {
    QString path;     // OS device path
    uint16_t vid = 0;
    uint16_t pid = 0;
    QString serial;   // from the device path (instance id)
};

/// Minimal bulk-transfer USB device. Windows: native WinUSB (no external libraries).
class UsbDevice {
public:
    UsbDevice();
    ~UsbDevice();
    UsbDevice(const UsbDevice &) = delete;
    UsbDevice &operator=(const UsbDevice &) = delete;

    static QList<UsbDeviceInfo> enumerate(uint16_t vid, const QList<uint16_t> &pids);

    bool open(const QString &path, QString *error);
    void close();
    bool isOpen() const;

    /// Returns bytes transferred or -1 on error (see lastError()).
    int bulkWrite(uint8_t ep, const uint8_t *data, int len, int timeoutMs = 2000);
    int bulkRead(uint8_t ep, uint8_t *data, int len, int timeoutMs = 2000);
    QString lastError() const { return m_lastError; }

    /// Human-readable list of interface 0 pipes (diagnostics).
    QString describePipes();
    void setEndpoints(uint8_t out, uint8_t in) { m_epOut = out; m_epIn = in; }
    bool resetPipe(uint8_t ep);
    uint8_t outEndpoint() const { return m_epOut; }
    uint8_t inEndpoint() const { return m_epIn; }

private:
    struct Impl;
    Impl *d;
    QString m_lastError;
    uint8_t m_epOut = 0x02;
    uint8_t m_epIn = 0x81;
};

} // namespace ast
