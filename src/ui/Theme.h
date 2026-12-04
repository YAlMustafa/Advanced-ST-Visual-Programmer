#pragma once
#include <QColor>
#include <QFont>
#include <QString>

class QApplication;

namespace ast {

struct ThemeColors {
    bool dark = true;
    QColor window, panel, raised, input, border, borderStrong;
    QColor text, textMuted, textFaint;
    QColor accent, accentHover, accentText, accentSoft;
    QColor success, warning, danger, info;
    QColor selection, cursor, rowAlt;
    QColor hexUndefined, hexModified, hexMismatchBg, hexAscii;
};

namespace Theme {
void apply(QApplication &app, bool dark);
const ThemeColors &colors();
bool isDark();
QFont monoFont(int pointSize = 10);
QString css(const QColor &c);
}

} // namespace ast
