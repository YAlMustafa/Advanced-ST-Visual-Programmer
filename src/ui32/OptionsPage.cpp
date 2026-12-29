#include "OptionsPage.h"
#include "ui/Ui.h"
#include "ui/Widgets.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace ast {

using namespace stm32;

namespace {
/// The wheel scrolls the list instead of changing a value by accident.
class QuietCombo : public QComboBox {
protected:
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};
int hexDigits(const OptionItem &i) { return std::max(1, (i.width + 3) / 4); }
QString hexOf(const OptionItem &i, uint32_t v) { return ui::hex(v, hexDigits(i)); }
}

OptionsPage::OptionsPage(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 10);
    root->setSpacing(8);
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr("Option bytes"));
    title->setObjectName("h1");
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(tr("Filter: RDP, watchdog, boot…"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setMaximumWidth(240);
    m_read = ui::button("read", tr("Read"), tr("Read the option bytes from the device (F6)"));
    m_discard = ui::button("undo", tr("Discard changes"));
    m_use = ui::button("production", tr("Use when programming"), tr("Puts these changes on the program page, so that every device gets them after its firmware"));
    m_apply = ui::button("program", tr("  Apply"), tr("Write the changes and restart the device"), "primary");
    head->addWidget(title);
    head->addSpacing(12);
    head->addWidget(m_filter);
    head->addStretch();
    head->addWidget(m_read);
    head->addWidget(m_discard);
    head->addWidget(m_use);
    head->addWidget(m_apply);
    root->addLayout(head);
    m_hint = ui::muted();
    root->addWidget(m_hint);
    m_tree = new QTreeWidget;
    m_tree->setColumnCount(3);
    m_tree->setHeaderLabels({tr("Name"), tr("Value"), tr("Meaning")});
    m_tree->setColumnWidth(0, 230);
    m_tree->setColumnWidth(1, 330);
    m_tree->header()->setStretchLastSection(true);
    m_tree->setSelectionMode(QAbstractItemView::NoSelection);
    m_tree->setFocusPolicy(Qt::NoFocus);
    m_tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_tree->setWordWrap(true);
    m_tree->setStyleSheet(QStringLiteral("QTreeWidget{border:none;background:transparent;} QTreeWidget::item{padding:3px 4px;}"));
    root->addWidget(m_tree, 1);
    m_empty = new EmptyState("options", tr("Option bytes"), {}, tr("Connect"));
    root->addWidget(m_empty, 1);
    connect(m_empty, &EmptyState::clicked, this, [this] { m_engine->isConnected() ? read() : emit connectRequested(); });

    connect(m_filter, &QLineEdit::textChanged, this, &OptionsPage::filter);
    connect(m_read, &QPushButton::clicked, this, &OptionsPage::read);
    connect(m_discard, &QPushButton::clicked, this, [this] { m_changes.clear(); rebuild(); });
    connect(m_apply, &QPushButton::clicked, this, &OptionsPage::apply);
    connect(m_use, &QPushButton::clicked, this, [this] {
        QStringList l;
        for (auto it = m_changes.begin(); it != m_changes.end(); ++it) l << QStringLiteral("%1=0x%2").arg(it.key()).arg(it.value(), 0, 16);
        emit useWhenProgramming(l.join(", "));
    });
    connect(m_engine, &Engine::stateChanged, this, [this] {
        if (m_engine->isConnected()) { m_fresh = false; }
        else if (m_engine->state() == Engine::State::Disconnected) {
            m_items.clear();
            m_changes.clear();
            m_fresh = false;
            rebuild();
        }
        updateButtons();
    });
    connect(m_engine, &Engine::started, this, &OptionsPage::updateButtons);
    connect(m_engine, &Engine::finished, this, [this] { updateButtons(); if (isVisible()) readIfNeeded(); });
    updateButtons();
}

void OptionsPage::showEvent(QShowEvent *e) { QWidget::showEvent(e); readIfNeeded(); }

void OptionsPage::readIfNeeded() { if (!m_fresh && m_engine->isConnected() && !m_engine->busy() && !m_engine->stoppedByProtection()) read(); }

void OptionsPage::read() {
    auto out = std::make_shared<QVector<OptionItem>>();
    m_fresh = true; // one attempt per connection
    m_engine->run(tr("Read option bytes"), [out](Target &t, OpContext &ctx) { *out = t.readOptions(ctx); }, [this, out](bool ok) {
        if (!ok) { m_hint->setText(m_engine->lastError()); return; }
        m_items = *out;
        m_changes.clear();
        rebuild();
    });
}

QString OptionsPage::valueText(const OptionItem &i, uint32_t v) const {
    for (const ObValue &x : i.values) if (x.value == v && !x.text.isEmpty()) return x.text;
    if (i.hasEquation) return tr("address %1").arg(ui::hex(v * i.eqMul + i.eqOff));
    return {};
}

void OptionsPage::rebuild() {
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();
    m_rows.clear();
    QHash<QString, QTreeWidgetItem *> groups;
    for (int k = 0; k < m_items.size(); ++k) {
        const OptionItem &i = m_items[k];
        QTreeWidgetItem *&g = groups[i.category];
        if (!g) {
            g = new QTreeWidgetItem(m_tree, {i.category});
            g->setFirstColumnSpanned(true);
            QFont f = font();
            f.setBold(true);
            g->setFont(0, f);
            g->setExpanded(true);
        }
        auto *row = new QTreeWidgetItem(g);
        m_rows.insert(k, row);
        row->setText(0, i.name);
        row->setToolTip(0, tr("%1, bits %2–%3, %4").arg(ui::hex(i.addr)).arg(i.offset).arg(i.offset + i.width - 1).arg(i.writable ? tr("can be changed") : tr("read only")));
        row->setToolTip(2, i.description);
        QWidget *w = nullptr;
        if (!i.writable) {
            w = ui::muted(QStringLiteral("%1  %2").arg(hexOf(i, i.value), valueText(i, i.value)));
        } else if (i.values.size() >= 2 && !i.byBit) {
            auto *c = new QuietCombo;
            for (const ObValue &v : i.values) {
                QString t = v.text.simplified();
                static const QRegularExpression filler(QStringLiteral("^or any value other than [^:]*: *"));
                t.remove(filler); // the value is shown in front of it
                if (!t.isEmpty()) t[0] = t[0].toUpper();
                if (t.size() > 60) t = t.left(58) + QStringLiteral("…");
                c->addItem(QStringLiteral("%1  %2").arg(hexOf(i, v.value), t), v.value);
                c->setItemData(c->count() - 1, v.text, Qt::ToolTipRole);
            }
            if (c->findData(i.value) < 0) c->insertItem(0, hexOf(i, i.value), i.value);
            c->setCurrentIndex(c->findData(i.value));
            c->setMaximumWidth(310);
            c->setFixedHeight(30);
            connect(c, qOverload<int>(&QComboBox::activated), this, [this, k, c](int) { edited(k, c->currentData().toUInt()); });
            w = c;
        } else if (i.width == 1) {
            auto *c = new QCheckBox(i.value ? tr("set (1)") : tr("not set (0)"));
            c->setChecked(i.value);
            connect(c, &QCheckBox::toggled, this, [this, k, c](bool on) { c->setText(on ? tr("set (1)") : tr("not set (0)")); edited(k, on); });
            w = c;
        } else {
            auto *e = new QLineEdit(hexOf(i, i.value));
            e->setFont(Theme::monoFont(9));
            e->setMaximumWidth(150);
            connect(e, &QLineEdit::editingFinished, this, [this, k, e] {
                const OptionItem &o = m_items[k];
                uint32_t v;
                const uint32_t max = o.width >= 32 ? 0xFFFFFFFFu : (1u << o.width) - 1;
                if (!ui::parse(e->text(), &v) || v > max) {
                    emit message(int(LogLevel::Warning), tr("%1 takes a hexadecimal value up to 0x%2").arg(o.name).arg(max, 0, 16));
                    v = m_changes.value(o.name, o.value);
                }
                e->setText(hexOf(o, v));
                edited(k, v);
            });
            w = e;
        }
        auto *cell = new QWidget; // keeps the editor centred when the description needs several lines
        auto *cv = new QVBoxLayout(cell);
        cv->setContentsMargins(0, 2, 0, 2);
        cv->addWidget(w);
        row->setSizeHint(1, QSize(0, 42));
        m_tree->setItemWidget(row, 1, cell);
        auto *d = ui::muted(i.description.simplified());
        d->setToolTip(i.description);
        m_tree->setItemWidget(row, 2, d);
    }
    m_tree->setUpdatesEnabled(true);
    filter(m_filter->text());
    updateButtons();
}

void OptionsPage::edited(int k, uint32_t value) {
    const OptionItem &i = m_items[k];
    if (value == i.value) m_changes.remove(i.name);
    else m_changes[i.name] = value;
    auto *row = m_rows.value(k);
    const bool changed = value != i.value;
    row->setForeground(0, changed ? Theme::colors().warning : Theme::colors().text);
    const QString why = changed ? irreversibleReason(i.name, value) : QString();
    row->setText(0, changed ? i.name + (why.isEmpty() ? QStringLiteral("  •") : tr("  • permanent!")) : i.name);
    if (!why.isEmpty()) row->setForeground(0, Theme::colors().danger);
    updateButtons();
}

void OptionsPage::updateButtons() {
    const bool idle = !m_engine->busy();
    const int n = int(m_changes.size());
    m_read->setEnabled(idle);
    m_discard->setVisible(n);
    m_use->setVisible(n);
    m_apply->setEnabled(idle && n && m_engine->isConnected());
    m_apply->setText(n ? tr("  Apply %n change(s)…", nullptr, n) : tr("  Apply"));
    if (n) m_apply->setText(n == 1 ? tr("  Apply 1 change…") : tr("  Apply %1 changes…").arg(n));
    if (m_items.isEmpty()) m_empty->setText(m_engine->isConnected() ? (m_engine->busy() ? tr("Reading…") : tr("They could not be read yet.")) : tr("Read-out protection, boot source, watchdogs, brown-out level and more.\nConnect to a device to see and change its settings."));
    else m_hint->setText(tr("%1 settings of the %2. Changes are written together, then the device restarts and the result is checked.").arg(m_items.size()).arg(ui::deviceName(m_engine->info().name)));
    m_tree->setVisible(!m_items.isEmpty());
    m_empty->setVisible(m_items.isEmpty());
    m_empty->setButton(m_engine->isConnected() ? tr("Read") : tr("Connect"), idle);
    m_hint->setVisible(!m_items.isEmpty() || !m_hint->text().isEmpty());
    m_filter->setVisible(!m_items.isEmpty());
    m_read->setVisible(!m_items.isEmpty());
    m_apply->setVisible(!m_items.isEmpty());
}

void OptionsPage::filter(const QString &text) {
    const QStringList words = text.toLower().split(' ', Qt::SkipEmptyParts);
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        auto *top = m_tree->topLevelItem(g);
        bool any = false;
        for (auto it = m_rows.begin(); it != m_rows.end(); ++it) {
            if (it.value()->parent() != top) continue;
            const QString all = (m_items[it.key()].name + ' ' + m_items[it.key()].description + ' ' + m_items[it.key()].category).toLower();
            const bool hit = std::all_of(words.begin(), words.end(), [&](const QString &w) { return all.contains(w); });
            it.value()->setHidden(!hit);
            any |= hit;
        }
        top->setHidden(!any);
    }
}

bool OptionsPage::confirm(QWidget *parent, const QStringList &changes, const QStringList &permanent) {
    QDialog d(parent);
    d.setWindowTitle(tr("Write option bytes"));
    d.setMinimumWidth(480);
    auto *l = new QVBoxLayout(&d);
    l->setSpacing(10);
    l->addWidget(new QLabel(tr("These option bytes are written. The device restarts afterwards.")));
    auto *list = new QLabel(changes.join('\n'));
    list->setFont(Theme::monoFont(9));
    list->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->addWidget(list);
    QCheckBox *sure = nullptr;
    if (!permanent.isEmpty()) {
        auto *f = new QFrame;
        f->setObjectName("bannerDanger");
        auto *fl = new QVBoxLayout(f);
        auto *t = new QLabel(tr("This cannot be undone, not even with a debug probe:\n\n%1").arg(permanent.join('\n')));
        t->setWordWrap(true);
        fl->addWidget(t);
        sure = new QCheckBox(tr("I understand that this is permanent"));
        fl->addWidget(sure);
        l->addWidget(f);
    }
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *ok = b->addButton(tr("Write option bytes"), QDialogButtonBox::AcceptRole);
    ok->setObjectName(sure ? "danger" : "primary");
    if (sure) {
        ok->setEnabled(false);
        b->button(QDialogButtonBox::Cancel)->setDefault(true);
        connect(sure, &QCheckBox::toggled, ok, &QPushButton::setEnabled);
    }
    connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    l->addWidget(b);
    return d.exec() == QDialog::Accepted;
}

void OptionsPage::apply() {
    if (focusWidget()) focusWidget()->clearFocus(); // takes over a value that is still being typed
    QStringList lines, permanent;
    for (const OptionItem &i : std::as_const(m_items)) {
        if (!m_changes.contains(i.name)) continue;
        const uint32_t v = m_changes.value(i.name);
        lines << QStringLiteral("%1:  %2 → %3").arg(i.name, hexOf(i, i.value), hexOf(i, v));
        const QString why = irreversibleReason(i.name, v);
        if (!why.isEmpty()) permanent << QStringLiteral("%1: %2").arg(i.name, why);
    }
    if (lines.isEmpty() || !confirm(this, lines, permanent)) return;
    auto out = std::make_shared<QVector<OptionItem>>();
    m_engine->run(tr("Write option bytes"), Engine::keepRunning([changes = m_changes, out](Target &t, OpContext &ctx) {
        t.writeOptions(changes, ctx);
        *out = t.readOptions(ctx);
    }), [this, out](bool ok) {
        if (!ok) return;
        m_items = *out;
        m_changes.clear();
        rebuild();
    });
}

} // namespace ast
