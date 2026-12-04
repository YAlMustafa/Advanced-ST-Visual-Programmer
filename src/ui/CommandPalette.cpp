#include "CommandPalette.h"
#include "Icons.h"
#include "Theme.h"
#include <QAction>
#include <QGraphicsDropShadowEffect>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

namespace ast {

CommandPalette::CommandPalette(QWidget *parent) : QDialog(parent, Qt::Popup | Qt::FramelessWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(16, 16, 16, 16);
    auto *frame = new QFrame;
    frame->setObjectName("card");
    auto *shadow = new QGraphicsDropShadowEffect(frame);
    shadow->setBlurRadius(40);
    shadow->setOffset(0, 10);
    shadow->setColor(QColor(0, 0, 0, 140));
    frame->setGraphicsEffect(shadow);
    outer->addWidget(frame);
    auto *l = new QVBoxLayout(frame);
    l->setContentsMargins(10, 10, 10, 10);
    l->setSpacing(8);
    m_edit = new QLineEdit;
    m_edit->setPlaceholderText(tr("Type a command…   e.g. \"program\", \"read eeprom\", \"theme\""));
    m_edit->addAction(Icons::get("search", Theme::colors().textMuted), QLineEdit::LeadingPosition);
    m_edit->setMinimumHeight(36);
    m_list = new QListWidget;
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setStyleSheet("QListWidget { background: transparent; border: none; }");
    l->addWidget(m_edit);
    l->addWidget(m_list);
    resize(620, 440);
    connect(m_edit, &QLineEdit::textChanged, this, &CommandPalette::filter);
    connect(m_list, &QListWidget::itemActivated, this, &CommandPalette::runCurrent);
    connect(m_list, &QListWidget::itemClicked, this, &CommandPalette::runCurrent);
    m_edit->installEventFilter(this);
}

void CommandPalette::popup() {
    if (auto *p = parentWidget()) {
        const QRect r = p->window()->geometry();
        move(r.center().x() - width() / 2, r.top() + 70);
    }
    m_edit->clear();
    filter({});
    show();
    raise();
    m_edit->setFocus();
}

void CommandPalette::filter(const QString &text) {
    m_list->clear();
    const QStringList words = text.toLower().split(' ', Qt::SkipEmptyParts);
    for (QAction *a : m_actions) {
        if (!a->isVisible() || a->text().isEmpty() || a->isSeparator()) continue;
        QString label = a->text().remove('&');
        const QString cat = a->property("category").toString();
        const QString hay = (cat + ' ' + label + ' ' + a->toolTip() + ' ' + a->property("keywords").toString()).toLower();
        bool ok = true;
        for (const auto &w : words) ok &= hay.contains(w);
        if (!ok) continue;
        auto *it = new QListWidgetItem(a->icon(), cat.isEmpty() ? label : QStringLiteral("%1:  %2").arg(cat, label));
        QString sc = a->shortcut().toString(QKeySequence::NativeText);
        if (!sc.isEmpty()) it->setToolTip(sc);
        it->setData(Qt::UserRole, QVariant::fromValue(static_cast<QObject *>(a)));
        if (!a->isEnabled()) it->setFlags(it->flags() & ~Qt::ItemIsEnabled);
        if (!sc.isEmpty()) it->setText(it->text() + QStringLiteral("      ") + sc);
        m_list->addItem(it);
    }
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsEnabled) { m_list->setCurrentRow(i); break; }
}

void CommandPalette::runCurrent() {
    auto *it = m_list->currentItem();
    if (!it || !(it->flags() & Qt::ItemIsEnabled)) return;
    auto *a = qobject_cast<QAction *>(it->data(Qt::UserRole).value<QObject *>());
    hide();
    if (a) a->trigger();
}

bool CommandPalette::eventFilter(QObject *o, QEvent *e) {
    if (o == m_edit && e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        int row = m_list->currentRow();
        switch (k->key()) {
        case Qt::Key_Down: m_list->setCurrentRow(std::min(m_list->count() - 1, row + 1)); return true;
        case Qt::Key_Up: m_list->setCurrentRow(std::max(0, row - 1)); return true;
        case Qt::Key_Return: case Qt::Key_Enter: runCurrent(); return true;
        case Qt::Key_Escape: hide(); return true;
        default: break;
        }
    }
    return QDialog::eventFilter(o, e);
}

} // namespace ast
