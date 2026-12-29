#include "Widgets.h"
#include "Ui.h"
#include <QAction>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QProgressBar>
#include <QScrollArea>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace ast {

// ------------------------------------------------------------------------------------------------ ActionPanel

ActionPanel::ActionPanel(const QString &text, const QString &tip, QWidget *parent) : QWidget(parent), m_label(text), m_tip(tip) {
    setObjectName("actionPanel");
    setAttribute(Qt::WA_StyledBackground);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 14);
    root->setSpacing(8);
    m_text = new QLabel;
    m_text->setWordWrap(true);
    m_text->setTextFormat(Qt::PlainText);
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_bar = new QProgressBar;
    m_bar->setFixedHeight(8);
    m_bar->setTextVisible(false);
    m_details = new QPushButton(tr("Show details in the log"));
    m_details->setObjectName("link");
    m_details->setCursor(Qt::PointingHandCursor);
    m_button = new QPushButton;
    m_button->setObjectName("primary");
    m_button->setMinimumHeight(44);
    root->addWidget(m_text);
    root->addWidget(m_details, 0, Qt::AlignLeft);
    root->addWidget(m_bar);
    root->addWidget(m_button);
    connect(m_button, &QPushButton::clicked, this, [this] { m_busy ? emit cancelRequested() : emit triggered(); });
    connect(m_details, &QPushButton::clicked, this, &ActionPanel::detailsRequested);
    render();
}

void ActionPanel::setReady(bool possible, const QString &hint) {
    if (m_possible == possible && m_hint == hint) return;
    m_possible = possible;
    m_hint = hint;
    render();
}

void ActionPanel::begin(const QString &title) {
    m_busy = true;
    m_result.clear();
    m_bar->setRange(0, 0);
    render();
    m_text->setText(title);
}

void ActionPanel::setProgress(qint64 done, qint64 total, const QString &text) {
    if (!m_busy) return;
    if (total > 0) {
        m_bar->setRange(0, 1000);
        m_bar->setValue(int(1000 * done / total));
    } else m_bar->setRange(0, 0);
    m_text->setText(text);
}

void ActionPanel::end(bool ok, const QString &text) {
    m_busy = false;
    m_ok = ok;
    m_result = text;
    render();
}

void ActionPanel::showProblem(const QString &text) {
    if (!m_busy) end(false, text);
}

void ActionPanel::clearResult() {
    if (m_result.isEmpty()) return;
    m_result.clear();
    if (!m_busy) render();
}

void ActionPanel::cancelling() {
    if (!m_busy) return;
    m_button->setEnabled(false);
    m_button->setText(tr("Cancelling…"));
}

void ActionPanel::render() {
    const auto &c = Theme::colors();
    ui::setStyleName(m_button, m_busy ? "plain" : "primary");
    m_button->setEnabled(m_busy || m_possible);
    m_button->setText(m_busy ? tr("  Cancel") : m_label);
    m_button->setToolTip(m_busy ? tr("Stop what is running (Esc)") : m_tip);
    m_button->setIcon(Icons::get(m_busy ? "stop" : "auto", m_busy ? c.textMuted : c.accentText));
    m_bar->setVisible(m_busy);
    m_details->setVisible(!m_busy && !m_ok && !m_result.isEmpty());
    if (m_busy) {
        ui::setStyleName(m_text, "actionText");
        return;
    }
    // First the colour, then the text: the label measures it with the style it has.
    ui::setStyleName(m_text, m_result.isEmpty() ? "actionHint" : m_ok ? "actionOk" : "actionError");
    m_text->setText(m_result.isEmpty() ? m_hint : m_ok ? QStringLiteral("✓  ") + m_result : m_result);
    m_text->setVisible(!m_text->text().isEmpty());
}

// ------------------------------------------------------------------------------------------------ Disclosure

Disclosure::Disclosure(const QString &title, QWidget *parent) : QWidget(parent) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(4);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_head = new QToolButton;
    m_head->setObjectName("disclosure");
    m_head->setText(title);
    m_head->setCheckable(true);
    m_head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_head->setCursor(Qt::PointingHandCursor);
    m_summary = new QLabel;
    m_summary->setObjectName("muted");
    m_summary->setWordWrap(true);
    row->addWidget(m_head);
    row->addWidget(m_summary, 1);
    root->addLayout(row);
    m_body = new QWidget;
    m_layout = new QVBoxLayout(m_body);
    m_layout->setContentsMargins(4, 2, 0, 4);
    m_layout->setSpacing(6);
    root->addWidget(m_body);
    m_body->hide();
    connect(m_head, &QToolButton::toggled, this, [this](bool on) { m_body->setVisible(on); refreshTheme(); });
    refreshTheme();
}

void Disclosure::setSummary(const QString &text, bool attention) {
    ui::setStyleName(m_summary, attention ? "attention" : "muted");
    m_summary->setText(text);
}
void Disclosure::setOpen(bool on) { m_head->setChecked(on); }
bool Disclosure::isOpen() const { return m_head->isChecked(); }
void Disclosure::refreshTheme() { m_head->setIcon(Icons::get(m_head->isChecked() ? "down" : "right", Theme::colors().textMuted)); }

// ------------------------------------------------------------------------------------------------ EmptyState

EmptyState::EmptyState(const QString &icon, const QString &title, const QString &text, const QString &button, QWidget *parent) : QFrame(parent), m_iconName(icon) {
    setObjectName("emptyState");
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 28, 24, 28);
    root->setSpacing(8);
    m_icon = new QLabel;
    m_icon->setAlignment(Qt::AlignCenter);
    auto *t = new QLabel(title);
    t->setObjectName("h1");
    t->setAlignment(Qt::AlignCenter);
    m_text = new QLabel(text);
    m_text->setObjectName("muted");
    m_text->setAlignment(Qt::AlignCenter);
    m_text->setWordWrap(true);
    root->addStretch();
    root->addWidget(m_icon);
    root->addWidget(t);
    root->addWidget(m_text);
    if (!button.isEmpty()) {
        m_button = new QPushButton(button);
        m_button->setMinimumHeight(36);
        m_button->setMinimumWidth(160);
        root->addSpacing(6);
        root->addWidget(m_button, 0, Qt::AlignCenter);
        connect(m_button, &QPushButton::clicked, this, &EmptyState::clicked);
    }
    root->addStretch();
    refreshTheme();
}

void EmptyState::setText(const QString &text) { m_text->setText(text); }
void EmptyState::setButton(const QString &text, bool visible) {
    if (!m_button) return;
    m_button->setText(text);
    m_button->setVisible(visible);
}
QPushButton *EmptyState::addLink(const QString &text) {
    auto *b = new QPushButton(text);
    b->setObjectName("link");
    b->setCursor(Qt::PointingHandCursor);
    auto *l = static_cast<QVBoxLayout *>(layout());
    l->insertWidget(l->count() - 1, b, 0, Qt::AlignCenter);
    return b;
}
void EmptyState::setDropZone(bool on, bool hot) { ui::setStyleName(this, !on ? "emptyState" : hot ? "dropZoneHot" : "dropZone"); }
void EmptyState::refreshTheme() { m_icon->setPixmap(Icons::pixmap(m_iconName, 34, Theme::colors().accent)); }

// ------------------------------------------------------------------------------------------------ FittingRow

FittingRow::FittingRow(QWidget *parent) : QWidget(parent) {
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSizeConstraint(QLayout::SetNoConstraint);
}

void FittingRow::setWanted(QWidget *w, bool on) {
    on ? (void)m_unwanted.remove(w) : (void)m_unwanted.insert(w);
    fit();
}

QSize FittingRow::minimumSizeHint() const {
    int w = 0, h = 0;
    for (int i = 0; i < m_row->count(); ++i) {
        const QWidget *c = m_row->itemAt(i)->widget();
        if (!c) continue;
        h = std::max(h, c->sizeHint().height());
        if (!c->isHidden() && !m_optional.contains(c)) w += c->sizeHint().width() + m_row->spacing();
    }
    return {w, h};
}

void FittingRow::fit() {
    if (m_fitting) return;
    m_fitting = true;
    int left = width() - minimumSizeHint().width();
    for (int i = int(m_optional.size()) - 1; i >= 0; --i) {
        QWidget *w = m_optional[i];
        const int need = w->sizeHint().boundedTo(w->maximumSize()).width() + m_row->spacing();
        const bool show = !m_unwanted.contains(w) && need <= left;
        if (show) left -= need;
        else if (!m_unwanted.contains(w)) left = 0; // never a less important one in its place
        w->setVisible(show);
    }
    m_fitting = false;
}

void FittingRow::resizeEvent(QResizeEvent *e) { QWidget::resizeEvent(e); fit(); }
bool FittingRow::event(QEvent *e) {
    const bool r = QWidget::event(e);
    if (e->type() == QEvent::LayoutRequest) { updateGeometry(); fit(); }
    return r;
}

// ------------------------------------------------------------------------------------------------ dock title, help

void setDockTitle(QDockWidget *dock) {
    auto *bar = new QWidget;
    auto *l = new QHBoxLayout(bar);
    l->setContentsMargins(10, 2, 4, 2);
    l->addWidget(ui::section(dock->windowTitle()));
    l->addStretch();
    auto *close = ui::button("close", {}, QCoreApplication::translate("ast", "Hide this panel (the View menu brings it back)"));
    close->setIconSize(QSize(12, 12));
    close->setFocusPolicy(Qt::NoFocus);
    l->addWidget(close);
    QObject::connect(close, &QPushButton::clicked, dock, &QDockWidget::close);
    dock->setTitleBarWidget(bar);
}

void showShortcuts(QWidget *parent, const QList<QAction *> &actions, const QList<QPair<QString, QString>> &more) {
    QStringList order;
    QHash<QString, QString> rows;
    auto add = [&](const QString &group, const QString &key, const QString &text) {
        if (!rows.contains(group)) order << group;
        rows[group] += QStringLiteral("<tr><td style='padding:3px 24px 3px 0'><b>%1</b></td><td style='padding:3px 0'>%2</td></tr>").arg(key.toHtmlEscaped(), text.toHtmlEscaped());
    };
    for (const QAction *a : actions)
        if (!a->shortcut().isEmpty()) add(a->property("category").toString(), a->shortcut().toString(QKeySequence::NativeText), QString(a->text()).replace("&&", "\x01").remove('&').replace('\x01', '&'));
    const QString other = QCoreApplication::translate("ast", "Other");
    add(other, "Ctrl+Shift+8", QCoreApplication::translate("ast", "STM8 workspace"));
    add(other, "Ctrl+Shift+3", QCoreApplication::translate("ast", "STM32 workspace"));
    for (const auto &m : more) add(other, m.first, m.second);
    QDialog d(parent);
    d.setWindowTitle(QCoreApplication::translate("ast", "Keyboard shortcuts"));
    d.resize(760, 560);
    auto *root = new QVBoxLayout(&d);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto *body = new QWidget;
    auto *cols = new QHBoxLayout(body);
    cols->setSpacing(36);
    QVBoxLayout *col[2];
    for (auto *&c : col) { c = new QVBoxLayout; cols->addLayout(c, 1); }
    int used[2] = {0, 0};
    for (const QString &g : std::as_const(order)) {
        const int k = used[1] < used[0];
        used[k] += int(rows[g].count("<tr>")) + 2;
        col[k]->addWidget(ui::section(g));
        auto *t = new QLabel("<table cellspacing=0>" + rows[g] + "</table>");
        t->setTextFormat(Qt::RichText);
        col[k]->addWidget(t);
        col[k]->addSpacing(12);
    }
    for (auto *c : col) c->addStretch();
    scroll->setWidget(body);
    root->addWidget(scroll, 1);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    root->addWidget(b);
    d.exec();
}

void openGuide(bool stm32) {
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/YAlMustafa/Advanced-ST-Visual-Programmer/blob/main/docs/guide/%1").arg(stm32 ? "STM32.md" : "STM8.md")));
}

} // namespace ast
