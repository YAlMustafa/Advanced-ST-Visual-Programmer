#pragma once
#include "core/Device.h"
#include "core/MemoryArea.h"
#include "core/OptionBytes.h"
#include "hw/Probe.h"
#include <QObject>
#include <QJsonObject>
#include <array>

namespace ast {

struct SequenceOptions {
    bool areas[AreaCount] = {true, true, false};
    bool eraseBefore = false;
    bool blankCheck = false;
    bool verifyAfter = true;
    bool runAfter = true;
    bool highSpeed = false;
    /// When verify finds differences: false = keep going (highlight, verify the rest, finish the
    /// sequence, report at the end); true = stop the sequence immediately.
    bool stopOnVerifyFail = false;
    bool autoUnprotect = true; // remove read-out protection (mass erase) without asking when the device is protected
};

struct Serialization {
    bool enabled = false;
    AreaKind area = AreaKind::Data;
    uint32_t address = 0x4000;
    int bytes = 4;
    bool bigEndian = true;
    quint64 next = 1;
    quint64 step = 1;
};

/// Application document: target selection + the three memory buffers.
class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(QObject *parent = nullptr);

    const Device &device() const { return m_device; }
    void setDevice(const QString &name);

    MemoryArea &area(AreaKind k) { return m_areas[size_t(k)]; }
    const MemoryArea &area(AreaKind k) const { return m_areas[size_t(k)]; }
    const OptionSpec &optionSpec() const { return OptionBytes::spec(m_device.optionLayout); }

    QList<ProbeInfo> probes() const { return m_probes; }
    void refreshProbes();
    const ProbeInfo *probe() const;
    void setProbe(const QString &id);
    QString probeId() const { return m_probeId; }
    /// The probe the user chose (saved in settings); probeId() may be a temporary fallback.
    QString preferredProbeId() const { return m_preferredProbeId; }

    SequenceOptions &sequence() { return m_seq; }
    Serialization &serialization() { return m_serial; }

    /// Load a firmware file. If `target` is set, binary files go there and only that area is filled;
    /// otherwise records are distributed to every area by address.
    QString loadFile(const QString &path, int target, QString *error);
    bool saveArea(AreaKind k, const QString &path, QString *error) const;
    void resetOptionsToDefault();
    void notifyChanged(AreaKind k) { emit areaChanged(k); }

    QJsonObject toJson() const;
    void fromJson(const QJsonObject &o);
    QString projectPath() const { return m_projectPath; }
    void setProjectPath(const QString &p) { m_projectPath = p; }
    /// Writes only the next serial number into the open project; other changes are saved when the user says so.
    /// Without this, opening the project again would give the same numbers a second time.
    bool saveNextSerial(QString *error) const;

    /// Apply the current serial number to the buffers (returns description) and advance counter.
    QString applySerial(bool advance);

signals:
    void deviceChanged();
    void areaChanged(ast::AreaKind kind);
    void probesChanged();

private:
    Device m_device;
    std::array<MemoryArea, AreaCount> m_areas;
    QList<ProbeInfo> m_probes;
    QString m_probeId, m_preferredProbeId;
    SequenceOptions m_seq;
    Serialization m_serial;
    QString m_projectPath;
};

} // namespace ast
