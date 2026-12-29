#include "OptionBytesView.h"
#include "Icons.h"
#include "Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>

namespace ast {

static QString h2(uint8_t v) { return QStringLiteral("%1").arg(v, 2, 16, QChar('0')).toUpper(); }
static QString h4(uint32_t v) { return QStringLiteral("0x%1").arg(v, 4, 16, QChar('0')).toUpper().replace("0X", "0x"); }

static void repolish(QWidget *w) {
    w->style()->unpolish(w);
    w->style()->polish(w);
}

OptionBytesView::OptionBytesView(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 10);
    root->setSpacing(10);

    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr("Option bytes"));
    title->setObjectName("h1");
    m_compStatus = new QLabel;
    m_ropStatus = new QLabel;
    m_devStatus = new QLabel;
    head->addWidget(title);
    head->addWidget(m_ropStatus);
    head->addWidget(m_compStatus);
    head->addWidget(m_devStatus);
    head->addStretch();
    auto mk = [&](const QString &icon, const QString &text, const QString &tip) {
        auto *b = new QPushButton(Icons::get(icon, Theme::colors().textMuted), text);
        b->setObjectName("ghost");
        b->setToolTip(tip);
        b->setProperty("uiIcon", icon);
        head->addWidget(b);
        return b;
    };
    auto *def = mk("undo", tr("Defaults"), tr("Restore factory default option bytes"));
    auto *rd = mk("read", tr("Read"), tr("Read option bytes from the target"));
    auto *vf = mk("verify", tr("Verify"), tr("Compare with the target"));
    auto *pg = new QPushButton(Icons::get("program", Theme::colors().accentText), tr("Program options"));
    pg->setObjectName("primary");
    pg->setProperty("uiIcon", "program");
    head->addWidget(pg);
    connect(def, &QPushButton::clicked, this, [this] { m_session->resetOptionsToDefault(); });
    connect(rd, &QPushButton::clicked, this, &OptionBytesView::readRequested);
    connect(vf, &QPushButton::clicked, this, &OptionBytesView::verifyRequested);
    connect(pg, &QPushButton::clicked, this, &OptionBytesView::programRequested);
    root->addLayout(head);

    m_banner = new QFrame;
    m_banner->setObjectName("bannerDanger");
    auto *bl = new QHBoxLayout(m_banner);
    bl->setContentsMargins(12, 8, 12, 8);
    auto *bi = new QLabel;
    bi->setPixmap(Icons::pixmap("shield", 18, Theme::colors().danger));
    m_bannerText = new QLabel;
    m_bannerText->setWordWrap(true);
    bl->addWidget(bi);
    bl->addWidget(m_bannerText, 1);
    root->addWidget(m_banner);

    auto *body = new QHBoxLayout;
    body->setSpacing(12);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_cards = new QWidget;
    m_grid = new QGridLayout(m_cards);
    m_grid->setContentsMargins(0, 0, 6, 0);
    m_grid->setSpacing(12);
    scroll->setWidget(m_cards);
    body->addWidget(scroll, 3);

    auto *rawBox = new QFrame;
    rawBox->setObjectName("card");
    auto *rl = new QVBoxLayout(rawBox);
    rl->setContentsMargins(10, 10, 10, 10);
    auto *rawTitle = new QLabel(tr("RAW BYTES"));
    rawTitle->setObjectName("sectionTitle");
    rl->addWidget(rawTitle);
    m_table = new QTableWidget(0, 4);
    m_table->setHorizontalHeaderLabels({tr("Address"), tr("Byte"), tr("Value"), tr("Device")});
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setShowGrid(false);
    m_table->setFont(Theme::monoFont(9));
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    rl->addWidget(m_table, 1);
    auto *hint = new QLabel(tr("Double-click a value to edit raw hex. Complement bytes (N…) are kept in sync automatically."));
    hint->setObjectName("muted");
    hint->setWordWrap(true);
    rl->addWidget(hint);
    rawBox->setMinimumWidth(290);
    body->addWidget(rawBox, 2);
    root->addLayout(body, 1);

    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (m_updating || it->column() != 2) return;
        bool ok;
        uint v = it->text().trimmed().remove("0x").toUInt(&ok, 16);
        const uint32_t addr = it->data(Qt::UserRole).toUInt();
        if (!ok || v > 0xff) { refreshValues(); return; }
        const bool companion = m_session->optionSpec().isCompanion(addr);
        commit([&](QByteArray &d) { d[int(addr - m_session->device().option.start)] = char(v); }, !companion);
    });

    rebuild();
}

void OptionBytesView::commit(const std::function<void(QByteArray &)> &change, bool fixComp) {
    MemoryArea &a = m_session->area(AreaKind::Option);
    change(a.data);
    if (fixComp) m_session->optionSpec().fixComplements(a.data, a.range.start);
    for (uint32_t addr : m_session->optionSpec().programAddresses()) a.defined[int(addr - a.range.start)] = 1;
    m_session->notifyChanged(AreaKind::Option);
}

void OptionBytesView::rebuild() {
    // clear cards
    while (auto *item = m_grid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_updaters.clear();
    const auto &spec = m_session->optionSpec();
    const uint32_t base = m_session->device().option.start;
    const auto &c = Theme::colors();
    int idx = 0;
    for (const auto &byte : spec.bytes) {
        auto *card = new QFrame;
        card->setObjectName("card");
        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(14, 12, 14, 12);
        cl->setSpacing(6);
        auto *hl = new QHBoxLayout;
        auto *name = new QLabel(QStringLiteral("<b>%1</b>").arg(byte.name));
        auto *addr = new QLabel(h4(byte.addr));
        addr->setObjectName("chip");
        addr->setFont(Theme::monoFont(8));
        auto *ttl = new QLabel(byte.title);
        ttl->setObjectName("muted");
        auto *val = new QLabel;
        val->setFont(Theme::monoFont(9));
        hl->addWidget(name);
        hl->addWidget(addr);
        hl->addWidget(ttl, 1);
        hl->addWidget(val);
        cl->addLayout(hl);
        auto *line = new QFrame;
        line->setObjectName("hline");
        cl->addWidget(line);

        const OptionByteDef b = byte;
        m_updaters << [this, b, val, card, base] {
            const QByteArray &d = m_session->area(AreaKind::Option).data;
            const auto &cc = Theme::colors();
            uint8_t v = uint8_t(d[int(b.addr - base)]);
            QString t = QStringLiteral("0x%1").arg(h2(v));
            if (b.comp != CompMode::None) {
                uint8_t n = uint8_t(d[int(b.compAddr - base)]);
                bool okc = b.comp == CompMode::Inverse ? n == uint8_t(~v) : true;
                t += QStringLiteral(" <span style='color:%1'>/ 0x%2 %3</span>")
                         .arg((okc ? cc.textMuted : cc.danger).name(), h2(n), okc ? "" : "✕");
            }
            val->setText(t);
            if (b.addr == base) {
                bool prot = OptionBytes::readoutProtected(m_session->device(), d);
                card->setObjectName(prot ? "cardDanger" : "card");
                repolish(card);
            }
        };

        for (const auto &f : spec.fields) {
            if (f.addr != byte.addr) continue;
            const OptionField field = f;
            if (f.type == OptionField::Bool) {
                auto *cb = new QCheckBox(f.label);
                cb->setToolTip(QStringLiteral("<b>%1</b><br>%2").arg(f.name, f.help.isEmpty() ? f.label : f.help));
                cl->addWidget(cb);
                connect(cb, &QCheckBox::toggled, this, [this, field, base](bool on) {
                    if (m_updating) return;
                    commit([&](QByteArray &d) { field.set(d, base, on ? 1 : 0); });
                });
                m_updaters << [this, cb, field, base] {
                    cb->setChecked(field.get(m_session->area(AreaKind::Option).data, base) != 0);
                };
            } else {
                auto *row = new QHBoxLayout;
                auto *lbl = new QLabel(f.label);
                lbl->setToolTip(QStringLiteral("<b>%1</b><br>%2").arg(f.name, f.help.isEmpty() ? f.label : f.help));
                row->addWidget(lbl, 1);
                if (f.type == OptionField::Choice) {
                    auto *combo = new QComboBox;
                    combo->setMinimumWidth(230);
                    for (const auto &ch : f.choices) combo->addItem(ch.label, ch.value);
                    row->addWidget(combo);
                    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, combo, field, base](int i) {
                        if (m_updating) return;
                        const int v = combo->itemData(i).toInt();
                        if (field.danger && OptionBytes::readoutProtected(m_session->device(), QByteArray(1, char(v))) ) {
                            // visual only here; the program action asks for confirmation
                        }
                        commit([&](QByteArray &d) { field.set(d, base, v); });
                    });
                    m_updaters << [this, combo, field, base] {
                        const int v = field.get(m_session->area(AreaKind::Option).data, base);
                        int i = combo->findData(v);
                        if (i < 0) {
                            // non-standard value: show it as a custom entry
                            for (int k = combo->count() - 1; k >= 0; --k)
                                if (combo->itemData(k, Qt::UserRole + 1).toBool()) combo->removeItem(k);
                            combo->addItem(tr("Custom value 0x%1").arg(h2(uint8_t(v))), v);
                            combo->setItemData(combo->count() - 1, true, Qt::UserRole + 1);
                            i = combo->count() - 1;
                        }
                        combo->setCurrentIndex(i);
                    };
                } else {
                    auto *spin = new QSpinBox;
                    spin->setRange(0, 255);
                    spin->setFixedWidth(90);
                    row->addWidget(spin);
                    connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [this, field, base](int v) {
                        if (m_updating) return;
                        commit([&](QByteArray &d) { field.set(d, base, v); });
                    });
                    m_updaters << [this, spin, field, base] {
                        spin->setValue(field.get(m_session->area(AreaKind::Option).data, base));
                    };
                }
                cl->addLayout(row);
            }
        }
        cl->addStretch();
        m_grid->addWidget(card, idx, 0);
        ++idx;
    }
    m_grid->setRowStretch(idx + 1, 1);
    Q_UNUSED(c);

    // raw table rows
    m_updating = true;
    const auto addrs = spec.programAddresses();
    m_table->setRowCount(addrs.size());
    for (int r = 0; r < addrs.size(); ++r) {
        const uint32_t a = addrs[r];
        const OptionByteDef *def = spec.byteAt(a);
        auto *ia = new QTableWidgetItem(h4(a));
        ia->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        QString nm = def ? (def->addr == a ? def->name : QStringLiteral("N") + def->name) : QStringLiteral("?");
        if (def && def->comp == CompMode::BootPair && def->compAddr == a) nm = def->name + QStringLiteral("+1");
        auto *in = new QTableWidgetItem(nm);
        in->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        auto *iv = new QTableWidgetItem;
        iv->setData(Qt::UserRole, a);
        auto *id = new QTableWidgetItem;
        id->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_table->setItem(r, 0, ia);
        m_table->setItem(r, 1, in);
        m_table->setItem(r, 2, iv);
        m_table->setItem(r, 3, id);
    }
    m_table->resizeColumnsToContents();
    m_updating = false;
    refreshValues();
}

void OptionBytesView::refreshValues() {
    m_updating = true;
    for (auto &u : m_updaters) u();
    const MemoryArea &a = m_session->area(AreaKind::Option);
    const auto &spec = m_session->optionSpec();
    const auto &c = Theme::colors();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const uint32_t addr = m_table->item(r, 2)->data(Qt::UserRole).toUInt();
        const int i = int(addr - a.range.start);
        m_table->item(r, 2)->setText(QStringLiteral("0x") + h2(uint8_t(a.data[i])));
        const bool modified = a.data[i] != a.baseline[i];
        m_table->item(r, 2)->setForeground(modified ? c.hexModified : c.text);
        if (a.hasDevice) {
            const bool diff = a.device[i] != a.data[i];
            m_table->item(r, 3)->setText(QStringLiteral("0x") + h2(uint8_t(a.device[i])) + (diff ? QStringLiteral("  ≠") : QString()));
            m_table->item(r, 3)->setForeground(diff ? c.danger : c.textMuted);
        } else {
            m_table->item(r, 3)->setText(QStringLiteral("—"));
            m_table->item(r, 3)->setForeground(c.textFaint);
        }
    }
    const QStringList bad = spec.invalidComplements(a.data, a.range.start);
    m_compStatus->setObjectName(bad.isEmpty() ? "chipOk" : "chipDanger");
    m_compStatus->setVisible(!bad.isEmpty());
    m_compStatus->setText(bad.isEmpty() ? tr("complements valid") : tr("invalid complement: %1").arg(bad.join(", ")));
    repolish(m_compStatus);
    const bool prot = OptionBytes::readoutProtected(m_session->device(), a.data);
    m_ropStatus->setObjectName(prot ? "chipDanger" : "chip");
    m_ropStatus->setText(prot ? tr("ROP enabled") : tr("ROP off"));
    repolish(m_ropStatus);
    m_banner->setVisible(prot);
    m_bannerText->setText(tr("<b>Read-out protection is enabled in this configuration.</b> After programming, flash and "
                             "EEPROM can no longer be read or reprogrammed until protection is removed, which "
                             "mass-erases the device."));
    if (a.hasDevice) {
        int diff = 0;
        for (uint32_t addr : spec.programAddresses()) diff += a.device[int(addr - a.range.start)] != a.data[int(addr - a.range.start)];
        m_devStatus->setObjectName(diff ? "chipWarn" : "chipOk");
        m_devStatus->setText(diff ? tr("%1 byte(s) differ from device").arg(diff) : tr("matches device"));
        m_devStatus->show();
        repolish(m_devStatus);
    } else {
        m_devStatus->hide();
    }
    m_updating = false;
}

} // namespace ast
