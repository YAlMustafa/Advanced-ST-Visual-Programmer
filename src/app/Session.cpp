#include "Session.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace ast {

Session::Session(QObject *parent) : QObject(parent) {
    setDevice(QStringLiteral("STM8S103F3"));
}

void Session::setDevice(const QString &name) {
    const Device *d = Devices::find(name);
    if (!d) d = &Devices::all().front();
    m_device = *d;
    for (int k = 0; k < AreaCount; ++k) m_areas[size_t(k)].reset(AreaKind(k), m_device.range(AreaKind(k)));
    resetOptionsToDefault();
    if (!m_device.eeprom.contains(m_serial.address) && !m_device.flash.contains(m_serial.address))
        m_serial.address = m_device.eeprom.start;
    emit deviceChanged();
}

void Session::resetOptionsToDefault() {
    MemoryArea &o = area(AreaKind::Option);
    o.data = optionSpec().defaults(m_device.option);
    for (uint32_t a : optionSpec().programAddresses()) o.defined[int(a - m_device.option.start)] = 1;
    emit areaChanged(AreaKind::Option);
}

void Session::refreshProbes() {
    m_probes = Probes::enumerate();
    // Use the probe the user chose when it is plugged in. Otherwise fall back (first real
    // ST-LINK, else the simulator) WITHOUT forgetting the choice, so a probe that was
    // unplugged for a moment is picked again — and the fallback is never saved.
    QString use;
    for (const auto &p : m_probes)
        if (p.id == m_preferredProbeId) use = p.id;
    if (use.isEmpty())
        for (const auto &p : m_probes)
            if (p.kind == ProbeInfo::StLink) { use = p.id; break; }
    if (use.isEmpty() && !m_probes.isEmpty()) use = m_probes.front().id;
    m_probeId = use;
    emit probesChanged();
}

const ProbeInfo *Session::probe() const {
    for (const auto &p : m_probes)
        if (p.id == m_probeId) return &p;
    return nullptr;
}

void Session::setProbe(const QString &id) {
    m_preferredProbeId = id;
    m_probeId = id;
    emit probesChanged();
}

QString Session::loadFile(const QString &path, int target, QString *error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return {};
    }
    const QByteArray content = f.readAll();
    ImageFormat fmt;
    Image img;
    const uint32_t binBase = target >= 0 ? m_device.range(AreaKind(target)).start : m_device.flash.start;
    try {
        img = HexFile::parse(path, content, binBase, &fmt);
    } catch (const std::exception &e) {
        if (error) *error = QString::fromUtf8(e.what());
        return {};
    }
    QStringList parts;
    int outsideAll = 0;
    for (int k = 0; k < AreaCount; ++k) {
        if (target >= 0 && k != target) continue;
        MemoryArea &a = area(AreaKind(k));
        // count only bytes that hit this area
        Image mine;
        for (const auto &s : img)
            if (s.addr < a.range.end() && s.end() > a.range.start) mine.push_back(s);
        if (mine.isEmpty()) continue;
        if (k != int(AreaKind::Option)) {
            a.data.fill(MemoryArea::kErased);
            a.defined.fill(0);
        }
        int placed = a.applyImage(mine);
        if (k == int(AreaKind::Option)) optionSpec().fixComplements(a.data, a.range.start);
        a.filePath = path;
        a.fileFormat = HexFile::formatName(fmt);
        a.hasDevice = false;
        a.markBaseline();
        parts << QStringLiteral("%1: %2 bytes").arg(Devices::areaShortName(AreaKind(k))).arg(placed);
        emit areaChanged(AreaKind(k));
    }
    // bytes outside every area
    for (const auto &s : img)
        for (int i = 0; i < s.bytes.size(); ++i) {
            uint32_t addr = s.addr + uint32_t(i);
            if (!m_device.flash.contains(addr) && !m_device.eeprom.contains(addr) && !m_device.option.contains(addr))
                ++outsideAll;
        }
    QString summary = QStringLiteral("%1 (%2) → %3").arg(QFileInfo(path).fileName(), HexFile::formatName(fmt),
                                                        parts.isEmpty() ? QStringLiteral("no data in device memory") : parts.join(", "));
    if (outsideAll)
        summary += QStringLiteral(" — %1 byte(s) outside %2 memory ignored").arg(outsideAll).arg(m_device.name);
    return summary;
}

bool Session::saveArea(AreaKind k, const QString &path, QString *error) const {
    const MemoryArea &a = area(k);
    const QString ext = QFileInfo(path).suffix().toLower();
    QByteArray out;
    if (ext == "bin") out = a.data;
    else if (ext == "s19" || ext == "srec" || ext == "mot") out = HexFile::writeSRecord(a.toImage(true));
    else out = HexFile::writeIntelHex(a.toImage(true));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(out);
    return true;
}

QString Session::applySerial(bool advance) {
    if (!m_serial.enabled) return {};
    MemoryArea &a = area(m_serial.area);
    if (!a.range.contains(m_serial.address) || !a.range.contains(m_serial.address + uint32_t(m_serial.bytes) - 1))
        return QStringLiteral("serial address outside %1").arg(Devices::areaName(m_serial.area));
    int base = int(m_serial.address - a.range.start);
    for (int i = 0; i < m_serial.bytes; ++i) {
        int shift = m_serial.bigEndian ? (m_serial.bytes - 1 - i) * 8 : i * 8;
        a.setByte(base + i, uint8_t((m_serial.next >> shift) & 0xff));
    }
    QString d = QStringLiteral("serial %1 @ 0x%2").arg(m_serial.next).arg(m_serial.address, 4, 16, QChar('0'));
    if (advance) m_serial.next += m_serial.step;
    emit areaChanged(m_serial.area);
    return d;
}

QJsonObject Session::toJson() const {
    QJsonObject o;
    o["format"] = "ast-programmer-project";
    o["version"] = 1;
    o["device"] = m_device.name;
    QJsonArray files;
    for (int k = 0; k < AreaCount; ++k) files.append(area(AreaKind(k)).filePath);
    o["files"] = files;
    o["options"] = QString::fromLatin1(area(AreaKind::Option).data.toHex());
    QJsonObject seq;
    QJsonArray areas;
    for (bool b : m_seq.areas) areas.append(b);
    seq["areas"] = areas;
    seq["erase"] = m_seq.eraseBefore;
    seq["blank"] = m_seq.blankCheck;
    seq["verify"] = m_seq.verifyAfter;
    seq["run"] = m_seq.runAfter;
    seq["highSpeed"] = m_seq.highSpeed;
    seq["stopOnVerifyFail"] = m_seq.stopOnVerifyFail;
    seq["autoUnprotect"] = m_seq.autoUnprotect;
    o["sequence"] = seq;
    QJsonObject ser;
    ser["enabled"] = m_serial.enabled;
    ser["area"] = int(m_serial.area);
    ser["address"] = qint64(m_serial.address);
    ser["bytes"] = m_serial.bytes;
    ser["bigEndian"] = m_serial.bigEndian;
    ser["next"] = QString::number(m_serial.next);
    ser["step"] = QString::number(m_serial.step);
    o["serialization"] = ser;
    return o;
}

bool Session::saveNextSerial(QString *error) const {
    if (m_projectPath.isEmpty()) return true;
    QFile in(m_projectPath);
    QJsonObject o = in.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(in.readAll()).object() : QJsonObject();
    in.close();
    QJsonObject ser = o["serialization"].toObject();
    if (o["format"].toString() != "ast-programmer-project" || !ser["enabled"].toBool()) return true;
    ser["next"] = QString::number(m_serial.next);
    o["serialization"] = ser;
    QSaveFile f(m_projectPath);
    if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) >= 0 && f.commit()) return true;
    if (error) *error = f.errorString();
    return false;
}

void Session::fromJson(const QJsonObject &o) {
    setDevice(o["device"].toString());
    const QJsonArray files = o["files"].toArray();
    for (int k = 0; k < AreaCount && k < files.size(); ++k) {
        const QString p = files[k].toString();
        if (!p.isEmpty() && QFileInfo::exists(p)) loadFile(p, k == int(AreaKind::Option) ? -1 : k, nullptr);
    }
    const QByteArray opt = QByteArray::fromHex(o["options"].toString().toLatin1());
    if (opt.size() == area(AreaKind::Option).size()) {
        area(AreaKind::Option).data = opt;
        emit areaChanged(AreaKind::Option);
    }
    const QJsonObject seq = o["sequence"].toObject();
    const QJsonArray areas = seq["areas"].toArray();
    for (int k = 0; k < AreaCount && k < areas.size(); ++k) m_seq.areas[k] = areas[k].toBool();
    m_seq.eraseBefore = seq["erase"].toBool();
    m_seq.blankCheck = seq["blank"].toBool();
    m_seq.verifyAfter = seq["verify"].toBool(true);
    m_seq.runAfter = seq["run"].toBool(true);
    m_seq.highSpeed = seq["highSpeed"].toBool();
    m_seq.stopOnVerifyFail = seq["stopOnVerifyFail"].toBool(false);
    m_seq.autoUnprotect = seq["autoUnprotect"].toBool(true);
    const QJsonObject ser = o["serialization"].toObject();
    m_serial.enabled = ser["enabled"].toBool();
    m_serial.area = AreaKind(ser["area"].toInt(int(AreaKind::Data)));
    m_serial.address = uint32_t(ser["address"].toInteger(m_device.eeprom.start));
    m_serial.bytes = ser["bytes"].toInt(4);
    m_serial.bigEndian = ser["bigEndian"].toBool(true);
    m_serial.next = ser["next"].toString("1").toULongLong();
    m_serial.step = ser["step"].toString("1").toULongLong();
    emit deviceChanged();
}

} // namespace ast
