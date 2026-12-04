#include "Icons.h"
#include "Theme.h"
#include <QFontDatabase>
#include <QHash>
#include <QPainter>
#include <QPainterPath>

namespace ast::Icons {

namespace {
const QHash<QString, ushort> &glyphs() {
    static const QHash<QString, ushort> g = {
        {"open", 0xE8E5},    {"save", 0xE74E},     {"read", 0xE896},     {"program", 0xE898},
        {"verify", 0xE73E},  {"erase", 0xE75C},    {"blank", 0xE9D5},    {"auto", 0xE768},
        {"stop", 0xE71A},    {"refresh", 0xE72C},  {"search", 0xE721},   {"settings", 0xE713},
        {"lock", 0xE72E},    {"unlock", 0xE785},   {"chip", 0xE950},     {"usb", 0xE88E},
        {"log", 0xE9D9},     {"info", 0xE946},     {"warning", 0xE7BA},  {"error", 0xEA39},
        {"goto", 0xE8AD},    {"fill", 0xE771},     {"undo", 0xE7A7},     {"redo", 0xE7A6},
        {"theme", 0xE793},   {"folder", 0xE8B7},   {"copy", 0xE8C8},     {"clear", 0xE894},
        {"production", 0xE945}, {"new", 0xE710},   {"project", 0xE8A5},  {"palette", 0xE8A1},
        {"memory", 0xEEA1},  {"options", 0xE9E9},  {"eeprom", 0xE8F1},   {"plug", 0xE703},
        {"close", 0xE711},   {"connect", 0xE703},  {"shield", 0xEA18},   {"keyboard", 0xE765},
        {"export", 0xEDE1},  {"help", 0xE897},     {"hash", 0xE8EC},     {"selectall", 0xE8B3},
    };
    return g;
}

QString iconFamily() {
    static const QString fam = [] {
        for (const char *f : {"Segoe Fluent Icons", "Segoe MDL2 Assets"})
            if (QFontDatabase::hasFamily(f)) return QString(f);
        return QString();
    }();
    return fam;
}
} // namespace

QPixmap pixmap(const QString &name, int size, const QColor &color) {
    QPixmap pm(size * 2, size * 2);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setPen(color);
    const QString fam = iconFamily();
    if (!fam.isEmpty() && glyphs().contains(name)) {
        QFont f(fam);
        f.setPixelSize(int(size * 0.82));
        p.setFont(f);
        p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, QString(QChar(glyphs().value(name))));
    } else {
        QFont f;
        f.setPixelSize(int(size * 0.6));
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, name.left(1).toUpper());
    }
    return pm;
}

QIcon get(const QString &name, const QColor &color) {
    const auto &c = Theme::colors();
    QColor normal = color.isValid() ? color : c.text;
    QIcon icon;
    for (int s : {16, 20, 24, 32}) {
        icon.addPixmap(pixmap(name, s, normal), QIcon::Normal);
        icon.addPixmap(pixmap(name, s, c.textFaint), QIcon::Disabled);
    }
    return icon;
}

QIcon appIcon() {
    QIcon icon;
    for (int s : {16, 24, 32, 48, 64, 128, 256}) {
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal m = s * 0.16, r = s * 0.18;
        QRectF body(m, m, s - 2 * m, s - 2 * m);
        // pins
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#7FE6F1"));
        const int pins = 3;
        for (int i = 0; i < pins; ++i) {
            qreal t = body.top() + body.height() * (i + 1) / (pins + 1) - s * 0.035;
            p.drawRoundedRect(QRectF(s * 0.03, t, m, s * 0.07), 1, 1);
            p.drawRoundedRect(QRectF(s - m - s * 0.03, t, m, s * 0.07), 1, 1);
            qreal l = body.left() + body.width() * (i + 1) / (pins + 1) - s * 0.035;
            p.drawRoundedRect(QRectF(l, s * 0.03, s * 0.07, m), 1, 1);
            p.drawRoundedRect(QRectF(l, s - m - s * 0.03, s * 0.07, m), 1, 1);
        }
        QLinearGradient g(body.topLeft(), body.bottomRight());
        g.setColorAt(0, QColor("#22C3D6"));
        g.setColorAt(1, QColor("#1272C4"));
        p.setBrush(g);
        p.drawRoundedRect(body, r, r);
        // stylised "A" bolt
        QPainterPath path;
        const QPointF c = body.center();
        const qreal w = body.width() * 0.26, h = body.height() * 0.30;
        path.moveTo(c.x() - w, c.y() + h);
        path.lineTo(c.x(), c.y() - h);
        path.lineTo(c.x() + w, c.y() + h);
        p.setPen(QPen(QColor("#04161A"), std::max(1.5, s * 0.075), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        p.drawLine(QPointF(c.x() - w * 0.5, c.y() + h * 0.25), QPointF(c.x() + w * 0.5, c.y() + h * 0.25));
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

} // namespace ast::Icons
