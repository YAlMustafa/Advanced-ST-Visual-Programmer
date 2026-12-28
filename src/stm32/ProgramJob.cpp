#include "ProgramJob.h"
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace ast::stm32 {

void FirmwareFile::load() {
    image.clear();
    error.clear();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { error = f.errorString(); return; }
    modified = QFileInfo(f).lastModified();
    try {
        image = HexFile::parse(path, f.readAll(), address, &format);
        if (image.isEmpty()) error = QStringLiteral("the file contains no data");
    } catch (const std::exception &e) {
        error = QString::fromUtf8(e.what());
    }
}

bool FirmwareFile::changedOnDisk() const {
    const QFileInfo i(path);
    return i.exists() && i.lastModified() != modified;
}

qint64 FirmwareFile::bytes() const {
    qint64 n = 0;
    for (const Segment &s : image) n += s.bytes.size();
    return n;
}

QByteArray SerialNumber::encode() const {
    QByteArray out;
    if (format == Text) {
        out = QByteArray::number(next).rightJustified(bytes, '0');
        if (out.size() > bytes) throw LinkError(QStringLiteral("The serial number %1 does not fit into %2 characters").arg(next).arg(bytes));
        return out;
    }
    if (bytes < 8 && next >> (8 * bytes)) throw LinkError(QStringLiteral("The serial number %1 does not fit into %2 bytes").arg(next).arg(bytes));
    for (int i = 0; i < bytes; ++i) {
        const int k = format == LittleEndian ? i : bytes - 1 - i;
        out.append(k < 8 ? char(next >> (8 * k)) : char(0));
    }
    return out;
}

void ProgramJob::addFiles(const QVector<FirmwareFile> &files) {
    qint64 before = 0;
    for (const Segment &s : std::as_const(image)) before += s.bytes.size();
    for (const FirmwareFile &f : files) {
        if (!f.enabled) continue;
        if (!f.error.isEmpty()) throw LinkError(QStringLiteral("%1: %2").arg(QFileInfo(f.path).fileName(), f.error));
        before += f.bytes();
        image += f.image;
    }
    image = HexFile::normalize(image);
    qint64 after = 0;
    for (const Segment &s : std::as_const(image)) after += s.bytes.size();
    if (after < before) m_overlap = QStringLiteral("The files overlap in %1 bytes. The later file in the list was used there.").arg(before - after);
}

QStringList ProgramJob::irreversible() const {
    QStringList out;
    for (auto it = optionBytes.begin(); it != optionBytes.end(); ++it) {
        const QString r = irreversibleReason(it.key(), it.value());
        if (!r.isEmpty()) out << QStringLiteral("%1 = 0x%2: %3").arg(it.key()).arg(it.value(), 0, 16).arg(r);
    }
    return out;
}

OptionChanges ProgramJob::parseOptions(const QString &text) {
    OptionChanges out;
    static const QRegularExpression sep(QStringLiteral("[,;\\s]+"));
    QString t = text;
    t.replace(QRegularExpression(QStringLiteral("\\s*=\\s*")), QStringLiteral("="));
    for (const QString &part : t.split(sep, Qt::SkipEmptyParts)) {
        const int eq = int(part.indexOf('='));
        bool ok = false;
        const uint32_t v = eq > 0 ? part.mid(eq + 1).toUInt(&ok, 0) : 0;
        if (!ok) throw LinkError(QStringLiteral("\"%1\" is not an option byte setting. Write NAME=value, for example RDP=0xBB.").arg(part));
        out.insert(part.left(eq), v);
    }
    return out;
}

ProgramResult ProgramJob::execute(Target &t, OpContext &ctx) const {
    if (!m_overlap.isEmpty()) ctx.log(LogLevel::Warning, m_overlap);
    if (removeProtection && t.info().rdpLevel == 1) t.removeProtection(ctx);
    ProgramResult r;
    if (!image.isEmpty()) r = t.program(image, options, ctx);
    if (!optionBytes.isEmpty()) {
        OptionChanges todo = optionBytes;
        for (const OptionItem &i : t.readOptions(ctx)) if (todo.contains(i.name) && todo.value(i.name) == i.value) todo.remove(i.name);
        if (todo.isEmpty()) ctx.log(LogLevel::Info, QStringLiteral("The option bytes already have the requested values"));
        else t.writeOptions(todo, ctx);
    }
    if (run) t.run(ctx);
    return r;
}

} // namespace ast::stm32
