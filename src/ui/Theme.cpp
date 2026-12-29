#include "Theme.h"
#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QStandardPaths>
#include <QPalette>
#include <QStyleFactory>

namespace ast::Theme {

namespace {
ThemeColors g_colors;

ThemeColors darkColors() {
    ThemeColors c;
    c.dark = true;
    c.window = QColor("#0E1015");
    c.panel = QColor("#13161C");
    c.raised = QColor("#191D25");
    c.input = QColor("#1D222B");
    c.border = QColor("#252A34");
    c.borderStrong = QColor("#343B48");
    c.text = QColor("#DDE2EA");
    c.textMuted = QColor("#A0A8B7");
    c.textFaint = QColor("#6C7485");
    c.accent = QColor("#22C3D6");
    c.accentHover = QColor("#4AD3E3");
    c.accentText = QColor("#04161A");
    c.accentSoft = QColor(34, 195, 214, 40);
    c.success = QColor("#3DD68C");
    c.warning = QColor("#F2B33D");
    c.danger = QColor("#F25C6E");
    c.info = QColor("#7AA2F7");
    c.selection = QColor(34, 195, 214, 70);
    c.cursor = QColor("#22C3D6");
    c.rowAlt = QColor(255, 255, 255, 6);
    c.hexUndefined = QColor("#3C4351");
    c.hexModified = QColor("#F2B33D");
    c.hexMismatchBg = QColor(242, 92, 110, 70);
    c.hexAscii = QColor("#A9B1C0");
    return c;
}

ThemeColors lightColors() {
    ThemeColors c;
    c.dark = false;
    c.window = QColor("#EEF0F3");
    c.panel = QColor("#F7F8FA");
    c.raised = QColor("#FFFFFF");
    c.input = QColor("#FFFFFF");
    c.border = QColor("#DCE0E6");
    c.borderStrong = QColor("#C3C9D2");
    c.text = QColor("#1A1E26");
    c.textMuted = QColor("#525B6A");
    c.textFaint = QColor("#858D9B");
    c.accent = QColor("#0B8EA0");
    c.accentHover = QColor("#0AA2B6");
    c.accentText = QColor("#FFFFFF");
    c.accentSoft = QColor(11, 142, 160, 30);
    c.success = QColor("#16A06A");
    c.warning = QColor("#C27C0E");
    c.danger = QColor("#D2364B");
    c.info = QColor("#3D6FD9");
    c.selection = QColor(11, 142, 160, 55);
    c.cursor = QColor("#0B8EA0");
    c.rowAlt = QColor(0, 0, 0, 7);
    c.hexUndefined = QColor("#BCC2CC");
    c.hexModified = QColor("#B86E00");
    c.hexMismatchBg = QColor(210, 54, 75, 50);
    c.hexAscii = QColor("#4B5362");
    return c;
}

QString styleSheet(const ThemeColors &c) {
    QString s = R"(
* { outline: 0; }
QWidget { color: @text; font-size: 9.5pt; }
QMainWindow, QDialog { background: @window; }
QMainWindow::separator { background: @window; width: 6px; height: 6px; }
QToolTip { background: @raised; color: @text; border: 1px solid @borderStrong; padding: 6px 8px; border-radius: 6px; }

QMenuBar { background: @window; padding: 5px 6px 1px 6px; }
QMenuBar::item { padding: 8px 11px; border-radius: 6px; background: transparent; }
QMenuBar::item:selected { background: @input; }
QMenu { background: @raised; border: 1px solid @borderStrong; border-radius: 8px; padding: 6px; }
QMenu::item { padding: 6px 28px 6px 12px; border-radius: 5px; }
QMenu::item:selected { background: @accentSoft; color: @text; }
QMenu::item:disabled { color: @textFaint; }
QMenu::separator { height: 1px; background: @border; margin: 5px 6px; }
QMenu::icon { padding-left: 8px; }

QToolBar { background: @window; border: none; padding: 6px 8px; spacing: 4px; }
QToolBar::separator { background: @border; width: 1px; margin: 6px 6px; }
QToolButton { background: transparent; border: 1px solid transparent; border-radius: 7px; padding: 5px 9px; color: @text; }
QToolButton:hover { background: @input; border-color: @border; }
QToolButton:pressed { background: @border; }
QToolButton:checked { background: @accentSoft; border-color: @accent; }
QToolButton:disabled { color: @textFaint; }
QToolButton#primaryAction { background: @accent; color: @accentText; font-weight: 600; padding: 5px 14px; }
QToolButton#primaryAction:hover { background: @accentHover; }
QToolButton#primaryAction:disabled { background: @border; color: @textMuted; }
QToolButton::menu-indicator { image: none; }
QToolButton#eraseMenu { padding-right: 24px; }
QToolButton#eraseMenu::menu-indicator { image: url(:/arrow.png); width: 9px; height: 9px; subcontrol-origin: padding; subcontrol-position: right center; right: 9px; }
QToolButton:focus, QPushButton:focus { border-color: @accent; }
QToolButton#disclosure { padding: 3px 6px 3px 0; margin-left: -4px; color: @textMuted; font-weight: 600; background: transparent; border-color: transparent; }
QToolButton#disclosure:hover { color: @text; background: @input; }
QToolButton#disclosure:focus { border-color: @border; }
QFrame#segments { background: @input; border: 1px solid @border; border-radius: 9px; }
QToolButton#segment { padding: 4px 16px; border-radius: 7px; color: @textMuted; font-weight: 600; }
QToolButton#segment:hover { color: @text; background: transparent; border-color: transparent; }
QToolButton#segment:checked { background: @accentSoft; border-color: @accent; color: @text; }

QDockWidget { color: @textMuted; font-weight: 600; titlebar-close-icon: none; }
QDockWidget::title { background: @window; padding: 6px 10px; text-align: left; }
QWidget#dockBody, QWidget#panelBody { background: @panel; border: 1px solid @border; border-radius: 10px; }

QTabWidget::pane { border: 1px solid @border; border-radius: 10px; background: @panel; top: -1px; }
QTabBar { qproperty-drawBase: 0; }
QTabBar::tab { background: transparent; color: @textMuted; padding: 8px 16px; margin-right: 2px; border: 1px solid transparent;
               border-top-left-radius: 8px; border-top-right-radius: 8px; }
QTabBar::tab:hover { color: @text; background: @input; }
QTabBar::tab:selected { color: @text; background: @panel; border-color: @border; border-bottom-color: @panel; }

QPushButton { background: @input; border: 1px solid @border; border-radius: 7px; padding: 6px 14px; color: @text; }
QPushButton:hover { border-color: @borderStrong; background: @raised; }
QPushButton:pressed { background: @border; }
QPushButton:disabled { color: @textFaint; background: @panel; }
QPushButton:default, QPushButton#primary { background: @accent; color: @accentText; border-color: @accent; font-weight: 600; }
QDialogButtonBox QPushButton { font-weight: 600; } /* as wide as the bold default button needs */
QPushButton#primary:hover { background: @accentHover; }
QPushButton#primary:disabled { background: @border; color: @textMuted; border-color: @border; }
QPushButton#danger { color: @danger; border-color: @danger; background: transparent; }
QPushButton#danger:hover { background: @dangerSoft; }
QPushButton#primary:focus { border-color: @text; }
QPushButton#link { background: transparent; border: none; color: @accent; padding: 0; text-align: left; }
QPushButton#link:hover { color: @accentHover; text-decoration: underline; }
QPushButton#ghost { background: transparent; border-color: transparent; color: @textMuted; padding: 4px 8px; }
QPushButton#ghost:hover { color: @text; background: @input; }

QLineEdit, QSpinBox, QComboBox, QPlainTextEdit, QTextEdit, QListWidget, QTableWidget, QAbstractSpinBox {
    background: @input; border: 1px solid @border; border-radius: 7px; padding: 5px 8px;
    selection-background-color: @selection; selection-color: @text; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QAbstractSpinBox:focus { border-color: @accent; }
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled { color: @textFaint; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/arrow.png); width: 10px; height: 10px; margin-right: 8px; }
QToolButton::menu-button { border: none; width: 16px; background: transparent; }
QToolButton::menu-arrow { image: url(:/arrow.png); width: 9px; height: 9px; }
QDockWidget::close-button, QDockWidget::float-button { border: none; background: transparent; padding: 2px; }
QDockWidget::close-button:hover, QDockWidget::float-button:hover { background: @input; border-radius: 4px; }
QComboBox QAbstractItemView { background: @raised; border: 1px solid @borderStrong; border-radius: 8px; padding: 4px;
                              selection-background-color: @accentSoft; outline: 0; }
QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { width: 0; border: none; }

QCheckBox { spacing: 8px; padding: 2px 0; }
QCheckBox::indicator, QAbstractItemView::indicator { width: 16px; height: 16px; border-radius: 4px; border: 1px solid @borderStrong; background: @input; }
QCheckBox::indicator:hover, QCheckBox::indicator:focus, QAbstractItemView::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked, QAbstractItemView::indicator:checked { background: @accent; border-color: @accent; image: url(:/check.svg); }
QCheckBox:disabled { color: @textFaint; }

QGroupBox { border: 1px solid @border; border-radius: 10px; margin-top: 18px; padding: 12px 10px 10px 10px; background: @raised; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: @textMuted; font-weight: 600; }

QScrollBar:vertical { background: transparent; width: 11px; margin: 2px; }
QScrollBar::handle:vertical { background: @borderStrong; border-radius: 3px; min-height: 30px; margin: 0 2px; }
QScrollBar::handle:vertical:hover { background: @textFaint; }
QScrollBar:horizontal { background: transparent; height: 11px; margin: 2px; }
QScrollBar::handle:horizontal { background: @borderStrong; border-radius: 3px; min-width: 30px; margin: 2px 0; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QHeaderView::section { background: @panel; color: @textMuted; border: none; border-bottom: 1px solid @border; padding: 6px 8px; font-weight: 600; }
QTableWidget { gridline-color: @border; border-radius: 8px; }
QTableWidget::item { padding: 4px; }
QTableWidget::item:selected { background: @accentSoft; color: @text; }
QListWidget::item { padding: 6px 8px; border-radius: 6px; }
QListWidget::item:selected { background: @accentSoft; color: @text; }

QProgressBar { background: @input; border: 1px solid @border; border-radius: 5px; height: 10px; text-align: center; color: transparent; }
QProgressBar::chunk { background: @accent; border-radius: 4px; }
QStatusBar { background: @window; color: @textMuted; }
QStatusBar::item { border: none; }
QLabel#muted { color: @textMuted; }
QLabel#faint { color: @textFaint; }
QLabel#sectionTitle { color: @textMuted; font-size: 8pt; font-weight: 700; letter-spacing: 1px; }
QWidget#actionPanel { background: @panel; border-top: 1px solid @border; border-bottom-left-radius: 10px; border-bottom-right-radius: 10px; }
QLabel#actionHint { color: @textMuted; }
QLabel#actionText { color: @text; font-weight: 600; }
QLabel#actionOk { color: @text; background: @okSoft; border: 1px solid @success; border-radius: 8px; padding: 7px 10px; font-weight: 600; }
QLabel#actionError { color: @text; background: @dangerSoft; border: 1px solid @danger; border-radius: 8px; padding: 7px 10px; }
QLabel#attention { color: @warning; }
QFrame#dropZone { border: 2px dashed @borderStrong; border-radius: 12px; background: @raised; }
QFrame#dropZoneHot { border: 2px dashed @accent; border-radius: 12px; background: @accentSoft; }
QFrame#emptyState { border: none; background: transparent; }
QLabel#h1 { font-size: 13pt; font-weight: 600; }
QLabel#chip { background: @input; border: 1px solid @border; border-radius: 9px; padding: 2px 9px; color: @textMuted; }
QLabel#chipAccent { background: @accentSoft; border: 1px solid @accent; border-radius: 9px; padding: 2px 9px; color: @text; }
QLabel#chipWarn { background: @warnSoft; border: 1px solid @warning; border-radius: 9px; padding: 2px 9px; color: @text; }
QLabel#chipDanger { background: @dangerSoft; border: 1px solid @danger; border-radius: 9px; padding: 2px 9px; color: @text; }
QLabel#chipOk { background: @okSoft; border: 1px solid @success; border-radius: 9px; padding: 2px 9px; color: @text; }
QFrame#card { background: @raised; border: 1px solid @border; border-radius: 10px; }
QFrame#cardDanger { background: @raised; border: 1px solid @danger; border-radius: 10px; }
QFrame#banner { background: @warnSoft; border: 1px solid @warning; border-radius: 8px; }
QFrame#bannerDanger { background: @dangerSoft; border: 1px solid @danger; border-radius: 8px; }
QFrame#hline { background: @border; max-height: 1px; min-height: 1px; border: none; }
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
)";
    auto soft = [](QColor col, int a) { col.setAlpha(a); return QStringLiteral("rgba(%1,%2,%3,%4)").arg(col.red()).arg(col.green()).arg(col.blue()).arg(a); };
    s.replace("@dangerSoft", soft(c.danger, 30));
    s.replace("@warnSoft", soft(c.warning, 28));
    s.replace("@okSoft", soft(c.success, 28));
    s.replace("@accentSoft", soft(c.accent, 38));
    s.replace("@selection", soft(c.accent, 70));
    const std::pair<const char *, QColor> vars[] = {
        {"@window", c.window}, {"@panel", c.panel}, {"@raised", c.raised}, {"@input", c.input},
        {"@borderStrong", c.borderStrong}, {"@border", c.border}, {"@textMuted", c.textMuted},
        {"@textFaint", c.textFaint}, {"@text", c.text}, {"@accentHover", c.accentHover},
        {"@accentText", c.accentText}, {"@accent", c.accent}, {"@success", c.success},
        {"@warning", c.warning}, {"@danger", c.danger}};
    for (const auto &v : vars) s.replace(v.first, v.second.name());
    return s;
}
} // namespace

QString css(const QColor &c) { return c.name(QColor::HexArgb); }

const ThemeColors &colors() { return g_colors; }
bool isDark() { return g_colors.dark; }

QFont monoFont(int pointSize) {
    for (const char *fam : {"Cascadia Mono", "JetBrains Mono", "Consolas"}) {
        if (QFontDatabase::hasFamily(fam)) {
            QFont f(fam, pointSize);
            f.setStyleHint(QFont::Monospace);
            return f;
        }
    }
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPointSize(pointSize);
    return f;
}

void apply(QApplication &app, bool dark) {
    g_colors = dark ? darkColors() : lightColors();
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    const auto &c = g_colors;
    p.setColor(QPalette::Window, c.window);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.input);
    p.setColor(QPalette::AlternateBase, c.panel);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::Button, c.input);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, c.accentText);
    p.setColor(QPalette::ToolTipBase, c.raised);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::PlaceholderText, c.textFaint);
    p.setColor(QPalette::Link, c.accent);
    p.setColor(QPalette::Disabled, QPalette::Text, c.textFaint);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, c.textFaint);
    p.setColor(QPalette::Disabled, QPalette::WindowText, c.textFaint);
    app.setPalette(p);
    QFont f("Segoe UI Variable Text", 9);
    if (!QFontDatabase::hasFamily(f.family())) f = QFont("Segoe UI", 9);
    app.setFont(f);
    // Render the checkbox tick once per theme into a temp PNG (no SVG plugin needed).
    const QString tick = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                             .filePath(QStringLiteral("ast_tick_%1.png").arg(dark ? "d" : "l"));
    {
        QImage img(32, 32, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing);
        pt.setPen(QPen(c.accentText, 4.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        pt.drawPolyline(QPolygonF({QPointF(8, 16.5), QPointF(13.5, 22), QPointF(24, 10)}));
        pt.end();
        img.save(tick);
    }
    const QString arrow = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                              .filePath(QStringLiteral("ast_arrow_%1.png").arg(dark ? "d" : "l"));
    {
        QImage img(20, 20, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter pt(&img);
        pt.setRenderHint(QPainter::Antialiasing);
        pt.setPen(QPen(c.textMuted, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        pt.drawPolyline(QPolygonF({QPointF(4, 7.5), QPointF(10, 13.5), QPointF(16, 7.5)}));
        pt.end();
        img.save(arrow);
    }
    QString sheet = styleSheet(c);
    sheet.replace(":/check.svg", QDir::fromNativeSeparators(tick));
    sheet.replace(":/arrow.png", QDir::fromNativeSeparators(arrow));
    app.setStyleSheet(sheet);
}

} // namespace ast::Theme
