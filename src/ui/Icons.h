#pragma once
#include <QColor>
#include <QIcon>
#include <QString>

namespace ast::Icons {
/// Icon rendered from the Windows "Segoe Fluent Icons" font (fallback: MDL2 / text).
/// `name` is a semantic id such as "open", "read", "program".
QIcon get(const QString &name, const QColor &color = QColor());
QPixmap pixmap(const QString &name, int size, const QColor &color);
/// Application/window icon (drawn chip logo).
QIcon appIcon();
}
