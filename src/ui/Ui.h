#pragma once
// Small helpers shared by the STM32 pages.
#include "ui/Icons.h"
#include "ui/Theme.h"
#include <QCoreApplication>
#include <QEvent>
#include <QRegularExpression>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QStyle>

namespace ast::ui {

inline QLabel *section(const QString &t) {
    auto *l = new QLabel(t.toUpper());
    l->setObjectName("sectionTitle");
    return l;
}
inline QLabel *muted(const QString &t = {}) {
    auto *l = new QLabel(t);
    l->setObjectName("muted");
    l->setWordWrap(true);
    return l;
}
inline QFrame *card() {
    auto *f = new QFrame;
    f->setObjectName("card");
    return f;
}
inline QPushButton *button(const QString &icon, const QString &text, const QString &tip = {}, const char *style = "ghost") {
    const auto &c = Theme::colors();
    const bool primary = qstrcmp(style, "primary") == 0;
    auto *b = new QPushButton(Icons::get(icon, primary ? c.accentText : c.textMuted), text);
    b->setObjectName(QString::fromLatin1(style));
    b->setToolTip(tip);
    b->setProperty("uiIcon", icon);
    return b;
}
/// Icons are pictures: they have to be drawn again after a theme change.
inline void refreshIcons(QWidget *root) {
    const auto &c = Theme::colors();
    for (auto *b : root->findChildren<QPushButton *>())
        if (const QString n = b->property("uiIcon").toString(); !n.isEmpty()) b->setIcon(Icons::get(n, b->objectName() == QLatin1String("primary") ? c.accentText : c.textMuted));
}
inline void setStyleName(QWidget *w, const char *name) {
    if (w->objectName() == QLatin1String(name)) return;
    w->setObjectName(QString::fromLatin1(name));
    w->style()->unpolish(w);
    w->style()->polish(w);
    QEvent e(QEvent::StyleChange); // frames measure their new padding only then
    QCoreApplication::sendEvent(w, &e);
    w->updateGeometry();
}
inline QString hex(uint32_t v, int digits = 8) { return "0x" + QStringLiteral("%1").arg(v, digits, 16, QChar('0')).toUpper(); }
inline QString size(qint64 b) {
    if (b >= 1048576 && b % 1048576 == 0) return QStringLiteral("%1 MB").arg(b / 1048576);
    if (b >= 1024 && b % 1024 == 0) return QStringLiteral("%1 KB").arg(b / 1024);
    if (b >= 10240) return QStringLiteral("%1 KB").arg(b / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 bytes").arg(b);
}
/// ST lists every variant: "STM32F405xx/F407xx/F415xx/F417xx" becomes "STM32F405/407/415/417".
inline QString deviceName(const QString &full) {
    static const QRegularExpression one(QStringLiteral("^(?:STM32)?([A-Z]+)(\\d+)xx$"));
    const QStringList parts = full.split('/');
    if (parts.size() < 2) return full;
    QStringList numbers;
    QString family;
    for (const QString &p : parts) {
        const auto m = one.match(p.trimmed());
        if (!m.hasMatch() || (!family.isEmpty() && m.captured(1) != family)) return full;
        family = m.captured(1);
        numbers << m.captured(2);
    }
    return "STM32" + family + numbers.join('/');
}
/// "0x08000000", "08000000h", "64K", "1M"; plain digits are hexadecimal when hexDefault is set.
inline bool parse(QString t, uint32_t *out, bool hexDefault = true) {
    t = t.trimmed().remove('_').remove(' ');
    quint64 mul = 1;
    if (t.endsWith('K', Qt::CaseInsensitive)) { mul = 1024; t.chop(1); hexDefault = false; }
    else if (t.endsWith('M', Qt::CaseInsensitive)) { mul = 1048576; t.chop(1); hexDefault = false; }
    bool ok = false;
    const quint64 v = (t.startsWith("0x", Qt::CaseInsensitive) ? t.mid(2).toULongLong(&ok, 16) : t.toULongLong(&ok, hexDefault ? 16 : 10)) * mul;
    if (!ok || v > 0xFFFFFFFFull) return false;
    *out = uint32_t(v);
    return true;
}

} // namespace ast::ui
