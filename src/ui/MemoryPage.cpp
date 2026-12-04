#include "MemoryPage.h"
#include "Icons.h"
#include "Theme.h"
#include <QApplication>
#include <QComboBox>
#include <QRegularExpression>
#include <QStyle>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace ast {

static QString sizeText(uint32_t bytes) {
    if (bytes >= 1024 && bytes % 1024 == 0) return QStringLiteral("%1 KB").arg(bytes / 1024);
    return QStringLiteral("%1 B").arg(bytes);
}

static QPushButton *ghost(const QString &icon, const QString &text, const QString &tip) {
    auto *b = new QPushButton(Icons::get(icon, Theme::colors().textMuted), text);
    b->setObjectName("ghost");
    b->setToolTip(tip);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

static QLabel *stat(const QString &objectName = "chip") {
    auto *l = new QLabel;
    l->setObjectName(objectName);
    l->setTextFormat(Qt::RichText);
    return l;
}

MemoryPage::MemoryPage(Session *session, AreaKind kind, QWidget *parent)
    : QWidget(parent), m_session(session), m_kind(kind) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 10, 10);
    root->setSpacing(8);

    // ---- header row
    auto *head = new QHBoxLayout;
    head->setSpacing(10);
    m_title = new QLabel(Devices::areaName(kind));
    m_title->setObjectName("h1");
    m_range = stat();
    m_file = stat("chipAccent");
    head->addWidget(m_title);
    head->addWidget(m_range);
    head->addWidget(m_file);
    head->addStretch();
    auto *bLoad = ghost("open", tr("Load"), tr("Load a HEX / S19 / BIN file into this area"));
    auto *bSave = ghost("save", tr("Save"), tr("Save this area to a file"));
    auto *bRead = ghost("read", tr("Read"), tr("Read this area from the target"));
    auto *bProg = ghost("program", tr("Program"), tr("Program this area only"));
    auto *bVer = ghost("verify", tr("Verify"), tr("Verify this area against the target"));
    for (auto *b : {bLoad, bSave, bRead, bProg, bVer}) head->addWidget(b);
    connect(bLoad, &QPushButton::clicked, this, [this] { emit loadRequested(m_kind); });
    connect(bSave, &QPushButton::clicked, this, [this] { emit saveRequested(m_kind); });
    connect(bRead, &QPushButton::clicked, this, [this] { emit readRequested(m_kind); });
    connect(bProg, &QPushButton::clicked, this, [this] { emit programRequested(m_kind); });
    connect(bVer, &QPushButton::clicked, this, [this] { emit verifyRequested(m_kind); });
    root->addLayout(head);

    // ---- stats row
    auto *stats = new QHBoxLayout;
    stats->setSpacing(8);
    m_used = stat();
    m_modified = stat();
    m_mismatch = stat();
    m_sum = stat();
    m_crc = stat();
    m_usage = new QProgressBar;
    m_usage->setFixedWidth(120);
    m_usage->setFixedHeight(8);
    m_usage->setTextVisible(false);
    stats->addWidget(m_used);
    stats->addWidget(m_usage);
    stats->addWidget(m_modified);
    stats->addWidget(m_mismatch);
    stats->addStretch();
    stats->addWidget(m_sum);
    stats->addWidget(m_crc);
    root->addLayout(stats);

    // ---- tools row
    auto *tools = new QHBoxLayout;
    tools->setSpacing(6);
    m_goto = new QLineEdit;
    m_goto->setPlaceholderText(tr("Go to address…  (Ctrl+G)"));
    m_goto->setFixedWidth(190);
    m_goto->setFont(Theme::monoFont(9));
    m_goto->addAction(Icons::get("goto", Theme::colors().textMuted), QLineEdit::LeadingPosition);
    m_find = new QLineEdit;
    m_find->setPlaceholderText(tr("Find bytes, e.g. 82 00 80   (Ctrl+F)"));
    m_find->setFont(Theme::monoFont(9));
    m_find->addAction(Icons::get("search", Theme::colors().textMuted), QLineEdit::LeadingPosition);
    m_findMode = new QComboBox;
    m_findMode->addItems({tr("Hex"), tr("Text")});
    m_findMode->setFixedWidth(78);
    auto *prev = new QToolButton;
    prev->setText(QStringLiteral("‹"));
    prev->setToolTip(tr("Find previous (Shift+Enter)"));
    auto *next = new QToolButton;
    next->setText(QStringLiteral("›"));
    next->setToolTip(tr("Find next (Enter)"));
    auto *fill = ghost("fill", tr("Fill…"), tr("Fill the selection with a value"));
    auto *clear = ghost("clear", tr("Clear"), tr("Mark selection as not loaded (Del)"));
    tools->addWidget(m_goto);
    tools->addWidget(m_find, 1);
    tools->addWidget(m_findMode);
    tools->addWidget(prev);
    tools->addWidget(next);
    tools->addSpacing(8);
    tools->addWidget(fill);
    tools->addWidget(clear);
    root->addLayout(tools);

    connect(m_goto, &QLineEdit::returnPressed, this, &MemoryPage::doGoto);
    connect(m_find, &QLineEdit::returnPressed, this, [this] {
        doFind(QApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    connect(prev, &QToolButton::clicked, this, [this] { doFind(true); });
    connect(next, &QToolButton::clicked, this, [this] { doFind(false); });
    connect(fill, &QPushButton::clicked, this, &MemoryPage::fillDialog);

    // ---- hex view inside a rounded frame
    auto *frame = new QFrame;
    frame->setObjectName("card");
    auto *fl = new QVBoxLayout(frame);
    fl->setContentsMargins(1, 1, 1, 1);
    m_view = new HexView;
    fl->addWidget(m_view);
    root->addWidget(frame, 1);
    connect(clear, &QPushButton::clicked, m_view, &HexView::clearSelection);
    connect(m_view, &HexView::edited, this, [this] { m_session->notifyChanged(m_kind); });

    m_view->setArea(&m_session->area(m_kind));
    refresh();
}

void MemoryPage::refresh() {
    MemoryArea &a = m_session->area(m_kind);
    if (m_view->area() != &a || m_view->area()->size() != a.size()) m_view->setArea(&a);
    else m_view->refresh();
    const auto &c = Theme::colors();
    m_range->setText(QStringLiteral("<span style='font-family:Consolas'>0x%1 – 0x%2</span> · %3")
                         .arg(a.range.start, 4, 16, QChar('0')).arg(a.range.end() - 1, 4, 16, QChar('0'))
                         .arg(sizeText(a.range.size)));
    if (!a.filePath.isEmpty()) {
        m_file->setText(QStringLiteral("%1 · %2").arg(QFileInfo(a.filePath).fileName(), a.fileFormat));
        m_file->setToolTip(a.filePath);
        m_file->show();
    } else if (a.hasDevice && a.definedCount() == a.size()) {
        m_file->setText(tr("read from device"));
        m_file->setToolTip({});
        m_file->show();
    } else {
        m_file->hide();
    }
    const int used = a.definedCount();
    m_used->setText(tr("Loaded <b>%1</b> / %2 bytes").arg(used).arg(a.size()));
    m_usage->setRange(0, std::max(1, a.size()));
    m_usage->setValue(used);
    const int mod = a.modifiedCount();
    m_modified->setText(QStringLiteral("<span style='color:%1'>●</span> %2 modified").arg(c.hexModified.name()).arg(mod));
    m_modified->setVisible(mod > 0);
    const int mis = a.mismatchCount();
    m_mismatch->setObjectName(mis ? "chipDanger" : "chipOk");
    m_mismatch->setText(mis ? tr("%1 differ from device").arg(mis) : tr("matches device"));
    m_mismatch->setVisible(a.hasDevice);
    m_mismatch->style()->unpolish(m_mismatch);
    m_mismatch->style()->polish(m_mismatch);
    m_sum->setText(QStringLiteral("SUM16 <b style='font-family:Consolas'>0x%1</b>").arg(HexFile::sum16(a.data), 4, 16, QChar('0')).toUpper().replace("0X", "0x"));
    m_crc->setText(QStringLiteral("CRC32 <b style='font-family:Consolas'>0x%1</b>").arg(HexFile::crc32(a.data), 8, 16, QChar('0')).toUpper().replace("0X", "0x"));
    m_sum->setToolTip(tr("16-bit sum of the whole area (same as STVP checksum)"));
}

void MemoryPage::focusGoto() { m_goto->setFocus(); m_goto->selectAll(); }
void MemoryPage::focusFind() { m_find->setFocus(); m_find->selectAll(); }

void MemoryPage::doGoto() {
    QString t = m_goto->text().trimmed();
    bool ok = false;
    uint32_t addr = t.startsWith("0x", Qt::CaseInsensitive) ? t.mid(2).toUInt(&ok, 16) : t.toUInt(&ok, 16);
    const auto &r = m_session->area(m_kind).range;
    if (ok && !r.contains(addr) && addr < r.size) addr += r.start; // allow offsets
    if (!ok || !m_view->gotoAddress(addr))
        emit status(tr("Address %1 is outside %2").arg(t, Devices::areaName(m_kind)));
}

void MemoryPage::doFind(bool backwards) {
    QByteArray pat;
    if (m_findMode->currentIndex() == 0) {
        QString h = m_find->text();
        h.remove(QRegularExpression("0[xX]|[\\s,]"));
        if (h.size() % 2) h.prepend('0');
        pat = QByteArray::fromHex(h.toLatin1());
    } else {
        pat = m_find->text().toLatin1();
    }
    if (pat.isEmpty()) return;
    if (!m_view->find(pat, backwards)) emit status(tr("Pattern not found"));
}

void MemoryPage::fillDialog() {
    bool ok;
    QString v = QInputDialog::getText(this, tr("Fill selection"),
                                      tr("Fill %1 selected byte(s) with value (hex):").arg(m_view->selLength()),
                                      QLineEdit::Normal, QStringLiteral("FF"), &ok);
    if (!ok) return;
    uint val = v.trimmed().remove("0x").toUInt(&ok, 16);
    if (ok && val <= 0xff) m_view->fillSelection(uint8_t(val));
}

} // namespace ast
