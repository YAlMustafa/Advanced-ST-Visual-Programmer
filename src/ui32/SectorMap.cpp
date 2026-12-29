#include "SectorMap.h"
#include "ui/Ui.h"
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>
#include <algorithm>

namespace ast {

using stm32::SectorState;

SectorMap::SectorMap(QWidget *parent) : QWidget(parent) {
    QSizePolicy p(QSizePolicy::Expanding, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}

void SectorMap::setRegion(const stm32::Region *r) {
    m_cells.clear();
    if (r) {
        const int group = int(r->sectors.size() / 1024) + 1;
        for (int i = 0; i < r->sectors.size(); i += group) {
            const auto &last = r->sectors[std::min<qsizetype>(i + group, r->sectors.size()) - 1];
            m_cells.push_back({r->sectors[i].addr, last.end() - r->sectors[i].addr});
        }
    }
    setPlanned(m_image);
    updateGeometry();
}

void SectorMap::setPlanned(const Image &image) {
    m_image = image;
    for (Cell &c : m_cells) {
        c.planned = std::any_of(image.begin(), image.end(), [&](const Segment &s) {
            return s.addr < c.addr + c.size && quint64(s.addr) + quint64(s.bytes.size()) > c.addr;
        });
    }
    update();
}

void SectorMap::setState(uint32_t addr, uint32_t size, SectorState s) {
    auto it = std::upper_bound(m_cells.begin(), m_cells.end(), addr, [](uint32_t a, const Cell &c) { return a < c.addr; });
    if (it != m_cells.begin()) --it;
    for (; it != m_cells.end() && it->addr < addr + size; ++it) if (it->addr + it->size > addr) it->state = s;
    update();
}

void SectorMap::resetStates() {
    for (Cell &c : m_cells) c.state = SectorState::Unknown;
    update();
}

void SectorMap::layout(int width, int *cols, int *cell) const {
    const int n = std::max<int>(1, int(m_cells.size()));
    const int size = n <= 32 ? 34 : n <= 128 ? 22 : n <= 300 ? 15 : 10;
    *cell = size;
    *cols = std::max(1, width / size);
}

int SectorMap::heightForWidth(int w) const {
    if (m_cells.isEmpty()) return kTop + 40;
    int cols, cell;
    layout(w, &cols, &cell);
    return kTop + int((m_cells.size() + cols - 1) / cols) * cell + 2;
}

QColor SectorMap::color(const Cell &c) const {
    const auto &t = Theme::colors();
    switch (c.state) {
    case SectorState::Same: return t.info;
    case SectorState::Erased: return t.textFaint;
    case SectorState::Writing: return t.warning;
    case SectorState::Written: return t.accent;
    case SectorState::Verified: return t.success;
    case SectorState::Failed: return t.danger;
    case SectorState::Unknown: break;
    }
    return t.input;
}

void SectorMap::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &t = Theme::colors();
    if (m_cells.isEmpty()) {
        p.setPen(t.textMuted);
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, tr("Connect a device to see its flash sectors here."));
        return;
    }
    // legend with counts
    int count[7] = {};
    for (const Cell &c : m_cells) ++count[int(c.state)];
    int planned = 0;
    for (const Cell &c : m_cells) planned += c.planned;
    int x = 0;
    auto legend = [&](const QColor &col, const QString &text, bool outline) {
        p.setPen(outline ? QPen(t.accent, 1.4) : QPen(Qt::NoPen));
        p.setBrush(outline ? QBrush(Qt::NoBrush) : QBrush(col));
        p.drawRoundedRect(QRectF(x + 1, 6, 10, 10), 2.5, 2.5);
        p.setPen(t.textMuted);
        const int w = p.fontMetrics().horizontalAdvance(text);
        p.drawText(x + 16, 0, w + 4, 22, Qt::AlignVCenter, text);
        x += w + 34;
    };
    legend({}, tr("used by the files: %1").arg(planned), true);
    static const struct { SectorState s; const char *text; } names[] = {
        {SectorState::Same, QT_TR_NOOP("unchanged, skipped: %1")}, {SectorState::Erased, QT_TR_NOOP("erased: %1")}, {SectorState::Writing, QT_TR_NOOP("writing: %1")},
        {SectorState::Written, QT_TR_NOOP("written: %1")}, {SectorState::Verified, QT_TR_NOOP("verified: %1")}, {SectorState::Failed, QT_TR_NOOP("failed: %1")}};
    for (const auto &n : names)
        if (count[int(n.s)]) { Cell c; c.state = n.s; legend(color(c), tr(n.text).arg(count[int(n.s)]), false); }

    int cols, cell;
    layout(width(), &cols, &cell);
    const double gap = cell > 14 ? 3 : 1.5, r = cell > 14 ? 4 : 2;
    for (int i = 0; i < m_cells.size(); ++i) {
        const Cell &c = m_cells[i];
        const QRectF q(i % cols * cell + gap / 2, kTop + i / cols * cell + gap / 2, cell - gap, cell - gap);
        p.setPen(QPen(c.planned ? t.accent : t.border, c.planned ? 1.4 : 1));
        p.setBrush(color(c));
        p.drawRoundedRect(q, r, r);
        if (cell >= 34) {
            QFont f = font();
            f.setPointSizeF(7.5);
            p.setFont(f);
            p.setPen(c.state == SectorState::Unknown ? t.textMuted : t.window);
            p.drawText(q, Qt::AlignCenter, c.size >= 1024 ? QStringLiteral("%1K").arg(c.size / 1024) : QString::number(c.size));
        }
    }
}

int SectorMap::cellAt(const QPoint &pos) const {
    int cols, cell;
    layout(width(), &cols, &cell);
    if (pos.y() < kTop || pos.x() < 0 || pos.x() >= cols * cell) return -1;
    const int i = (pos.y() - kTop) / cell * cols + pos.x() / cell;
    return i < m_cells.size() ? i : -1;
}

bool SectorMap::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const int i = cellAt(h->pos());
        if (i < 0) { QToolTip::hideText(); return true; }
        const Cell &c = m_cells[i];
        static const char *names[] = {QT_TR_NOOP("not touched"), QT_TR_NOOP("unchanged, skipped"), QT_TR_NOOP("erased"), QT_TR_NOOP("writing"),
                                      QT_TR_NOOP("written"), QT_TR_NOOP("verified"), QT_TR_NOOP("failed")};
        QToolTip::showText(h->globalPos(), QStringLiteral("%1 – %2 (%3)\n%4%5").arg(ui::hex(c.addr), ui::hex(c.addr + c.size - 1), ui::size(c.size),
                                                                                  tr(names[int(c.state)]), c.planned ? tr(", used by the files") : QString()), this);
        return true;
    }
    return QWidget::event(e);
}

} // namespace ast
