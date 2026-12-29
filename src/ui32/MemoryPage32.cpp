#include "MemoryPage32.h"
#include "ui/Ui.h"
#include "ui/Widgets.h"
#include "ui/HexView.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QSettings>
#include <QVBoxLayout>
#include <cstring>

namespace ast {

using namespace stm32;

MemoryPage32::MemoryPage32(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 10);
    root->setSpacing(8);
    auto *row = new QHBoxLayout;
    m_region = new QComboBox;
    m_region->setMinimumWidth(190);
    m_region->setToolTip(tr("Memory of the connected device"));
    m_addr = new QLineEdit("0x08000000");
    m_size = new QLineEdit("0x400");
    for (auto *e : {m_addr, m_size}) { e->setFont(Theme::monoFont(9)); e->setMaximumWidth(120); }
    m_size->setToolTip(tr("Number of bytes: 0x400, 64K, 1M"));
    m_read = ui::button("read", tr("  Read"), tr("Read this range from the device (F6)"), "primary");
    row->addWidget(m_region);
    row->addWidget(new QLabel(tr("Address")));
    row->addWidget(m_addr);
    row->addWidget(new QLabel(tr("Size")));
    row->addWidget(m_size);
    row->addWidget(m_read);
    m_live = new QCheckBox(tr("Live"));
    m_live->setToolTip(tr("Reads the visible part again and again while the firmware runs. Changed bytes are highlighted."));
    row->addWidget(m_live);
    row->addStretch();
    m_find = new QLineEdit;
    m_find->setPlaceholderText(tr("Find: hex bytes or \"text\""));
    m_find->setClearButtonEnabled(true);
    m_find->setMaximumWidth(220);
    row->addWidget(m_find);
    root->addLayout(row);

    auto *row2 = new QHBoxLayout;
    m_state = ui::muted();
    row2->addWidget(m_state, 1);
    m_next = ui::button("goto", tr("Next difference"));
    m_compare = ui::button("verify", tr("Compare with file…"), tr("Marks every byte that differs from a firmware file"));
    m_save = ui::button("save", tr("Save as…"), tr("HEX, S19 or BIN"));
    m_write = ui::button("program", tr("  Write changes"), tr("Programs the edited bytes. Other data in the same flash sectors is kept."), "primary");
    row2->addWidget(m_next);
    row2->addWidget(m_compare);
    row2->addWidget(m_save);
    row2->addWidget(m_write);
    root->addLayout(row2);

    m_view = new HexView;
    root->addWidget(m_view, 1);
    m_empty = new EmptyState("memory", tr("Nothing read yet"), tr("Choose a range above and press Read. Bytes can be edited here and written back.\nEvery kind of memory works: flash, RAM, registers of the peripherals."), tr("Read the whole flash"));
    root->addWidget(m_empty, 1);
    connect(m_empty, &EmptyState::clicked, this, &MemoryPage32::wholeFlashRequested);
    m_info = ui::muted();
    m_info->setFont(Theme::monoFont(9));
    m_info->setMinimumHeight(20);
    root->addWidget(m_info);

    connect(m_region, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        const QStringList d = m_region->itemData(i).toStringList();
        if (d.size() != 2) return;
        m_addr->setText(d[0]);
        m_size->setText(d[1]);
        if (m_engine->isConnected()) read();
    });
    connect(m_read, &QPushButton::clicked, this, &MemoryPage32::read);
    connect(m_addr, &QLineEdit::returnPressed, this, [this] {
        uint32_t a;
        // Inside the shown range the address field works as "go to".
        if (ui::parse(m_addr->text(), &a) && m_area.size() && m_view->gotoAddress(a)) return;
        read();
    });
    connect(m_size, &QLineEdit::returnPressed, this, &MemoryPage32::read);
    connect(m_find, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(m_save, &QPushButton::clicked, this, &MemoryPage32::saveAs);
    connect(m_compare, &QPushButton::clicked, this, &MemoryPage32::compareWith);
    connect(m_next, &QPushButton::clicked, this, &MemoryPage32::nextDifference);
    connect(m_write, &QPushButton::clicked, this, &MemoryPage32::writeChanges);
    connect(m_view, &HexView::cursorMoved, this, &MemoryPage32::updateInfo);
    connect(m_view, &HexView::edited, this, [this] { updateInfo(); updateButtons(); });
    connect(m_view->undoStack(), &QUndoStack::cleanChanged, this, &MemoryPage32::updateButtons);
    connect(m_live, &QCheckBox::toggled, this, [this](bool on) {
        m_view->setReadOnly(on);
        on ? m_liveTimer.start(200) : m_liveTimer.stop();
        if (!on) { m_area.baseline = m_area.data; m_view->refresh(); }
        updateButtons();
    });
    connect(&m_liveTimer, &QTimer::timeout, this, &MemoryPage32::liveTick);
    for (auto s : {&Engine::stateChanged, &Engine::infoChanged}) connect(m_engine, s, this, [this] { refreshRegions(); updateButtons(); });
    connect(m_engine, &Engine::started, this, &MemoryPage32::updateButtons);
    connect(m_engine, &Engine::finished, this, &MemoryPage32::updateButtons);
    refreshRegions();
    updateButtons();
}

void MemoryPage32::refreshRegions() {
    const int keep = m_region->currentIndex();
    m_region->clear();
    for (const Region &r : m_engine->regions()) {
        if (!m_engine->isConnected()) break;
        m_region->addItem(QStringLiteral("%1 (%2)").arg(r.name, ui::size(r.size)),
                          QStringList{ui::hex(r.addr), r.size > 0x100000 && r.kind == RegionKind::External ? "0x10000" : "0x" + QString::number(r.size, 16).toUpper()});
    }
    if (!m_region->count()) m_region->addItem(tr("Not connected"));
    m_region->setCurrentIndex(std::clamp(keep, 0, m_region->count() - 1));
}

void MemoryPage32::updateButtons() {
    const bool busy = m_engine->busy(), data = m_area.size() > 0;
    m_read->setEnabled(!busy);
    m_write->setEnabled(!busy && data && !m_live->isChecked() && !m_view->undoStack()->isClean());
    m_view->setVisible(data);
    m_info->setVisible(data);
    m_state->setVisible(data);
    m_empty->setVisible(!data);
    m_empty->setButton(tr("Read the whole flash"), !busy);
    for (auto *b : {m_write, m_save, m_compare}) b->setVisible(data);
    m_find->setVisible(data);
    m_live->setVisible(data);
    m_save->setEnabled(data);
    m_compare->setEnabled(data);
    m_next->setVisible(m_differences > 0);
    m_live->setEnabled(m_engine->isConnected() && data);
    if (!m_engine->isConnected() && m_live->isChecked()) m_live->setChecked(false);
}

void MemoryPage32::showData(uint32_t addr, const QByteArray &data) {
    const Region *r = m_engine->regionAt(addr);
    m_area = MemoryArea();
    m_area.range = {addr, uint32_t(data.size())};
    m_area.erased = char(r ? r->erased : 0xFF);
    m_area.data = m_area.baseline = m_area.device = data;
    m_area.defined = QByteArray(data.size(), 1);
    m_differences = -1;
    m_view->setArea(&m_area);
    m_state->setText(tr("%1 – %2, %3, CRC32 %4").arg(ui::hex(addr), ui::hex(addr + uint32_t(data.size()) - 1), ui::size(data.size()), ui::hex(HexFile::crc32(data))));
    updateInfo();
    updateButtons();
}

void MemoryPage32::readRange(uint32_t addr, uint32_t size) {
    m_addr->setText(ui::hex(addr));
    m_size->setText("0x" + QString::number(size, 16).toUpper());
    read();
}

void MemoryPage32::read() {
    uint32_t a, n;
    if (!ui::parse(m_addr->text(), &a) || !ui::parse(m_size->text(), &n) || !n) {
        emit message(int(LogLevel::Warning), tr("Enter an address like 0x08000000 and a size like 0x400 or 64K"));
        return;
    }
    if (n > 0x10000000u || quint64(a) + n > 0x100000000ull) {
        emit message(int(LogLevel::Warning), tr("This range is too large"));
        return;
    }
    // The size is often left over from another memory: stop at the end of this one.
    if (const Region *r = m_engine->regionAt(a); r && quint64(a) + n > quint64(r->addr) + r->size) {
        n = uint32_t(quint64(r->addr) + r->size - a);
        m_size->setText("0x" + QString::number(n, 16).toUpper());
    }
    if (!m_view->undoStack()->isClean() &&
        QMessageBox::question(this, tr("Read again"), tr("Discard the changes that are not written yet?")) != QMessageBox::Yes) return;
    m_live->setChecked(false);
    auto out = std::make_shared<QByteArray>();
    m_engine->run(tr("Read memory"), [a, n, out](Target &t, OpContext &ctx) { *out = t.read(a, n, ctx); },
                  [this, a, out](bool ok) { if (ok) showData(a, *out); });
}

void MemoryPage32::writeChanges() {
    if (m_area.data.size() != m_area.baseline.size()) return;
    Image img;
    const QByteArray &d = m_area.data, &b = m_area.baseline;
    for (int i = 0; i < d.size(); ++i) {
        if (d[i] == b[i]) continue;
        int e = i;
        while (e < d.size() && d[e] != b[e]) ++e;
        img.push_back({m_area.range.start + uint32_t(i), d.mid(i, e - i)});
        i = e;
    }
    if (img.isEmpty()) return;
    const uint32_t a = m_area.range.start;
    auto back = std::make_shared<QByteArray>(d);
    m_engine->run(tr("Write changes"), Engine::keepRunning([img, a, back](Target &t, OpContext &ctx) {
        Image flash;
        for (const Segment &s : img) {
            const Region *r = t.regionAt(s.addr);
            if (r && r->kind != RegionKind::Ram) flash.push_back(s);
            else t.writeRam(s.addr, s.bytes, ctx);
        }
        if (!flash.isEmpty()) {
            ProgramOptions o;
            o.keepRest = true;
            t.program(flash, o, ctx);
        }
        // Show what the device holds now; only the written parts can have changed.
        for (const Segment &s : img) back->replace(qsizetype(s.addr - a), s.bytes.size(), t.read(s.addr, uint32_t(s.bytes.size()), ctx));
    }), [this, a, back](bool ok) {
        if (!ok) return;
        const int at = m_view->cursor();
        showData(a, *back);
        m_view->gotoOffset(at);
    });
}

void MemoryPage32::liveTick() {
    if (!isVisible() || m_engine->busy() || !m_area.size()) return;
    const int off = m_view->firstVisibleOffset() & ~3;
    const int len = std::min(m_area.size() - off, (m_view->visibleBytes() + 16) & ~3);
    if (len <= 0) return;
    const uint32_t start = m_area.range.start;
    auto out = std::make_shared<QByteArray>();
    m_engine->peek([start, off, len, out](Target &t, OpContext &ctx) { *out = t.read(start + uint32_t(off), uint32_t(len), ctx); }, [this, start, off, out](bool ok) {
        if (!ok || m_area.range.start != start || off + out->size() > m_area.data.size() || !m_live->isChecked()) return;
        m_area.baseline = m_area.data;             // the previous reading: differences are shown as changed
        m_area.data.replace(off, out->size(), *out);
        m_view->refreshRange(off, int(out->size()));
        updateInfo();
    });
}

void MemoryPage32::compareWith() {
    if (!m_area.size()) return;
    const QString p = QFileDialog::getOpenFileName(this, tr("Compare with"), QSettings().value("stm32/lastDir").toString(),
                                                   tr("Firmware (*.hex *.ihx *.s19 *.srec *.mot *.bin *.elf *.axf *.out);;All files (*)"));
    if (p.isEmpty()) return;
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly)) { emit message(int(LogLevel::Error), f.errorString()); return; }
    try {
        compareImage(HexFile::parse(p, f.readAll(), m_area.range.start), QFileInfo(p).fileName());
    } catch (const std::exception &e) {
        emit message(int(LogLevel::Error), tr("%1: %2").arg(QFileInfo(p).fileName(), QString::fromUtf8(e.what())));
    }
}

void MemoryPage32::compareImage(const Image &img, const QString &name) {
    m_area.device = m_area.data;
    int compared = 0;
    const quint64 a0 = m_area.range.start, a1 = a0 + quint64(m_area.size());
    for (const Segment &s : img) {
        const quint64 lo = std::max<quint64>(s.addr, a0), hi = std::min<quint64>(quint64(s.addr) + quint64(s.bytes.size()), a1);
        if (lo >= hi) continue;
        memcpy(m_area.device.data() + (lo - a0), s.bytes.constData() + (lo - s.addr), hi - lo);
        compared += int(hi - lo);
    }
    m_area.hasDevice = true;
    m_view->setOtherName(name);
    m_differences = m_area.mismatchCount();
    m_view->refresh();
    if (!compared) m_state->setText(tr("%1 has no data in this range").arg(name));
    else m_state->setText(m_differences ? tr("%1 of %2 compared bytes differ from %3").arg(m_differences).arg(compared).arg(name) : tr("Identical to %1 (%2 compared)").arg(name, ui::size(compared)));
    updateButtons();
    if (m_differences) nextDifference();
}

void MemoryPage32::nextDifference() {
    const int n = m_area.size();
    int i = m_view->cursor();
    while (i < n && m_area.differsFromDevice(i)) ++i;                    // end of this block
    int left = n;
    while (left-- > 0 && !m_area.differsFromDevice(i % n)) ++i;
    m_view->gotoOffset(i % n);
}

void MemoryPage32::saveAs() {
    if (!m_area.size()) return;
    const QString p = QFileDialog::getSaveFileName(this, tr("Save memory"), QStringLiteral("%1/%2_%3.hex").arg(QSettings().value("stm32/lastDir").toString(),
                                                   m_engine->info().name.isEmpty() ? "memory" : QString(m_engine->info().name).replace('/', '-'), QString::number(m_area.range.start, 16)),
                                                   tr("Intel HEX (*.hex);;Motorola S-record (*.s19);;Binary (*.bin)"));
    if (p.isEmpty()) return;
    const QString ext = QFileInfo(p).suffix().toLower();
    const Image img{{m_area.range.start, m_area.data}};
    QFile f(p);
    const QByteArray out = ext == "bin" ? m_area.data : ext == "s19" || ext == "srec" || ext == "mot" ? HexFile::writeSRecord(img) : HexFile::writeIntelHex(img);
    if (!f.open(QIODevice::WriteOnly) || f.write(out) != out.size()) emit message(int(LogLevel::Error), tr("Cannot save %1: %2").arg(p, f.errorString()));
    else emit message(int(LogLevel::Success), tr("Saved %1").arg(p));
}

void MemoryPage32::find(bool backwards) {
    const QString t = m_find->text().trimmed();
    if (t.isEmpty() || !m_area.size()) return;
    QByteArray pat;
    QString h = t;
    h.remove(' ').remove("0x");
    if (!t.startsWith('"') && h.size() % 2 == 0 && std::all_of(h.begin(), h.end(), [](QChar c) { return isxdigit(c.toLatin1()); })) pat = QByteArray::fromHex(h.toLatin1());
    else pat = QString(t).remove('"').toUtf8();
    if (!m_view->find(pat, backwards)) emit message(int(LogLevel::Warning), tr("Not found in this range: %1").arg(t));
}

void MemoryPage32::focusFind() { m_find->setFocus(); m_find->selectAll(); }
void MemoryPage32::focusAddress() { m_addr->setFocus(); m_addr->selectAll(); }

void MemoryPage32::updateInfo() {
    const int i = m_view->cursor();
    if (i >= m_area.data.size()) { m_info->clear(); return; }
    quint64 v = 0;
    const int n = std::min<int>(4, int(m_area.data.size()) - i);
    for (int k = 0; k < n; ++k) v |= quint64(uint8_t(m_area.data[i + k])) << (8 * k);
    QString s = QStringLiteral("%1   u8 %2").arg(ui::hex(m_area.range.start + uint32_t(i))).arg(v & 0xFF);
    if (n >= 2) s += QStringLiteral("   u16 %1").arg(v & 0xFFFF);
    if (n >= 4) {
        float f;
        const uint32_t w = uint32_t(v);
        memcpy(&f, &w, 4);
        s += QStringLiteral("   u32 %1 = %2   i32 %3   float %4").arg(ui::hex(w)).arg(w).arg(int32_t(w)).arg(double(f), 0, 'g', 7);
    }
    if (m_view->hasRangeSelection()) s += tr("   %1 bytes selected").arg(m_view->selLength());
    m_info->setText(s);
}

} // namespace ast
