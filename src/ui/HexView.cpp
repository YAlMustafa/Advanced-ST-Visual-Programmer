#include "HexView.h"
#include "Theme.h"
#include <QApplication>
#include <QClipboard>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QToolTip>
#include <QUndoCommand>

namespace ast {

// ---------------------------------------------------------------------------------------------
class ByteEditCommand : public QUndoCommand {
public:
    ByteEditCommand(HexView *view, int offset, const QByteArray &bytes, const QString &label)
        : QUndoCommand(label), m_view(view), m_area(view->area()), m_offset(offset), m_newData(bytes) {
        m_oldData = m_area->data.mid(offset, bytes.size());
        m_oldDef = m_area->defined.mid(offset, bytes.size());
    }
    void redo() override {
        m_area->data.replace(m_offset, m_newData.size(), m_newData);
        m_area->defined.replace(m_offset, m_newData.size(), QByteArray(m_newData.size(), 1));
        m_view->refreshRange(m_offset, int(m_newData.size()));
        emit m_view->edited();
    }
    void undo() override {
        m_area->data.replace(m_offset, m_oldData.size(), m_oldData);
        m_area->defined.replace(m_offset, m_oldDef.size(), m_oldDef);
        m_view->refreshRange(m_offset, int(m_oldData.size()));
        emit m_view->edited();
    }
    int id() const override { return 0x4845; }
    bool mergeWith(const QUndoCommand *other) override {
        // merge consecutive single-byte typing into one undo step
        auto *o = static_cast<const ByteEditCommand *>(other);
        if (o->m_area != m_area || o->text() != text() || text() != QStringLiteral("Type")) return false;
        if (o->m_offset == m_offset + m_newData.size() - 1 || o->m_offset == m_offset + m_newData.size()) {
            int rel = o->m_offset - m_offset;
            if (rel == m_newData.size()) {
                m_newData.append(o->m_newData);
                m_oldData.append(o->m_oldData);
                m_oldDef.append(o->m_oldDef);
            } else {
                m_newData.replace(rel, o->m_newData.size(), o->m_newData);
            }
            return true;
        }
        return false;
    }

private:
    HexView *m_view;
    MemoryArea *m_area;
    int m_offset;
    QByteArray m_newData, m_oldData, m_oldDef;
};

// Special mark undo command for "clear" (sets undefined)
class ClearCommand : public QUndoCommand {
public:
    ClearCommand(HexView *view, MemoryArea *area, int offset, int len)
        : QUndoCommand(QStringLiteral("Clear")), m_view(view), m_area(area), m_offset(offset) {
        m_oldData = area->data.mid(offset, len);
        m_oldDef = area->defined.mid(offset, len);
    }
    void redo() override {
        m_area->data.replace(m_offset, m_oldData.size(), QByteArray(m_oldData.size(), m_area->erased));
        m_area->defined.replace(m_offset, m_oldDef.size(), QByteArray(m_oldDef.size(), 0));
        m_view->refreshRange(m_offset, int(m_oldData.size()));
        emit m_view->edited();
    }
    void undo() override {
        m_area->data.replace(m_offset, m_oldData.size(), m_oldData);
        m_area->defined.replace(m_offset, m_oldDef.size(), m_oldDef);
        m_view->refreshRange(m_offset, int(m_oldData.size()));
        emit m_view->edited();
    }

private:
    HexView *m_view;
    MemoryArea *m_area;
    int m_offset;
    QByteArray m_oldData, m_oldDef;
};

// ---------------------------------------------------------------------------------------------
HexView::HexView(QWidget *parent) : QAbstractScrollArea(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setFrameShape(QFrame::NoFrame);
    viewport()->setMouseTracking(true);
    viewport()->setCursor(Qt::IBeamCursor);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    updateMetrics();
}

void HexView::changeEvent(QEvent *e) {
    if (e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange) viewport()->update();
    QAbstractScrollArea::changeEvent(e);
}

void HexView::setArea(MemoryArea *area) {
    m_area = area;
    m_undo.clear();
    m_cursor = m_anchor = 0;
    m_nibble = 0;
    refresh();
    verticalScrollBar()->setValue(0);
}

void HexView::refresh() {
    if (m_area) {
        m_cursor = std::clamp(m_cursor, 0, std::max(0, m_area->size() - 1));
        m_anchor = std::clamp(m_anchor, 0, std::max(0, m_area->size() - 1));
    }
    rebuildMinimap();
    updateScroll();
    viewport()->update();
}

void HexView::updateMetrics() {
    m_font = Theme::monoFont(10);
    QFontMetrics fm(m_font);
    m_cw = fm.horizontalAdvance(QLatin1Char('0'));
    m_lh = fm.height() + 6;
    m_ascent = fm.ascent() + 3;
    m_headerH = m_lh + 6;
    m_xAddr = 14;
    m_xHex = m_xAddr + 8 * m_cw + 18;
    m_xAscii = m_xHex + kBytesPerRow * 3 * m_cw + m_cw + 18;
}

int HexView::rows() const { return m_area ? (m_area->size() + kBytesPerRow - 1) / kBytesPerRow : 0; }
int HexView::visibleRows() const { return std::max(1, (viewport()->height() - m_headerH) / m_lh); }

void HexView::updateScroll() {
    verticalScrollBar()->setRange(0, std::max(0, rows() - visibleRows()));
    verticalScrollBar()->setPageStep(visibleRows());
    verticalScrollBar()->setSingleStep(1);
    const int contentW = m_xAscii + kBytesPerRow * m_cw + 24 + kMinimapW;
    horizontalScrollBar()->setRange(0, std::max(0, contentW - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
}

void HexView::resizeEvent(QResizeEvent *e) {
    QAbstractScrollArea::resizeEvent(e);
    updateScroll();
}

QRect HexView::minimapRect() const {
    return QRect(viewport()->width() - kMinimapW - 4, m_headerH, kMinimapW, viewport()->height() - m_headerH - 4);
}

int HexView::firstVisibleOffset() const { return verticalScrollBar()->value() * kBytesPerRow; }

void HexView::refreshRange(int offset, int len) {
    rebuildMinimap(offset, len);
    viewport()->update();
}

void HexView::rebuildMinimap(int offset, int len) {
    const int buckets = 256;
    if (len < 0 || m_map.size() != buckets) { m_map.clear(); len = -1; }
    if (!m_area) return;
    m_map.resize(buckets);
    const int n = m_area->size();
    if (!n) return;
    const int b0 = len < 0 ? 0 : std::max(0, int(qint64(offset) * buckets / n) - 1);
    const int b1 = len < 0 ? buckets : std::min(buckets, int(qint64(offset + len) * buckets / n) + 2);
    for (int b = b0; b < b1; ++b) {
        int s = int(qint64(n) * b / buckets), e = int(qint64(n) * (b + 1) / buckets);
        uint8_t st = 0;
        for (int i = s; i < e; ++i) {
            if (m_area->differsFromDevice(i)) { st = 3; break; }
            if (m_area->isModified(i)) st = std::max<uint8_t>(st, 2);
            else if (m_area->isDefined(i) && m_area->data[i] != m_area->erased) st = std::max<uint8_t>(st, 1);
        }
        m_map[b] = st;
    }
}

void HexView::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    const auto &c = Theme::colors();
    p.fillRect(viewport()->rect(), c.panel);
    if (!m_area || m_area->size() == 0) {
        p.setPen(c.textMuted);
        p.drawText(viewport()->rect(), Qt::AlignCenter, tr("No memory area"));
        return;
    }
    p.setFont(m_font);
    const int xo = -horizontalScrollBar()->value();
    const int first = verticalScrollBar()->value();
    const int last = std::min(rows(), first + visibleRows() + 1);
    const int s0 = selStart(), s1 = selStart() + selLength() - 1;
    const bool focused = hasFocus();
    const QByteArray &data = m_area->data;
    static const char *hexd = "0123456789ABCDEF";

    for (int r = first; r < last; ++r) {
        const int y = m_headerH + (r - first) * m_lh;
        if (r % 2) p.fillRect(QRect(0, y, viewport()->width(), m_lh), c.rowAlt);
        const uint32_t rowAddr = m_area->range.start + uint32_t(r * kBytesPerRow);
        const bool cursorRow = m_cursor / kBytesPerRow == r;
        p.setPen(cursorRow ? c.accent : c.textMuted);
        p.drawText(xo + m_xAddr, y + m_ascent, QStringLiteral("%1").arg(rowAddr, m_area->range.end() > 0xFFFFFF ? 8 : 6, 16, QChar('0')).toUpper());

        for (int col = 0; col < kBytesPerRow; ++col) {
            const int i = r * kBytesPerRow + col;
            if (i >= m_area->size()) break;
            const int hx = xo + m_xHex + col * 3 * m_cw + (col >= 8 ? m_cw : 0);
            const int ax = xo + m_xAscii + col * m_cw;
            const bool sel = i >= s0 && i <= s1 && (hasRangeSelection());
            const bool mismatch = m_area->differsFromDevice(i);
            if (mismatch) {
                p.fillRect(QRect(hx - m_cw / 2, y + 1, 3 * m_cw, m_lh - 2), c.hexMismatchBg);
                p.fillRect(QRect(ax, y + 1, m_cw, m_lh - 2), c.hexMismatchBg);
            }
            if (sel) {
                const bool edge = col == 7 || col == kBytesPerRow - 1 || i == s1;
                const int w = edge ? 3 * m_cw : 3 * m_cw + (col == 7 ? m_cw : 0);
                p.fillRect(QRect(hx - m_cw / 2, y + 1, edge ? w - m_cw / 2 : w, m_lh - 2), c.selection);
                p.fillRect(QRect(ax, y + 1, m_cw, m_lh - 2), c.selection);
            }
            const uint8_t v = uint8_t(data[i]);
            QColor fg = !m_area->isDefined(i) ? c.hexUndefined
                        : m_area->isModified(i) ? c.hexModified
                        : (v == uint8_t(m_area->erased) ? c.textMuted : c.text);
            if (mismatch) fg = c.danger;
            p.setPen(fg);
            const char txt[3] = {hexd[v >> 4], hexd[v & 15], 0};
            p.drawText(hx, y + m_ascent, QString::fromLatin1(txt));
            p.setPen(!m_area->isDefined(i) ? c.hexUndefined : (mismatch ? c.danger : c.hexAscii));
            const QChar ch = (v >= 0x20 && v < 0x7f) ? QChar(v) : QChar(0x00B7);
            p.drawText(ax, y + m_ascent, QString(ch));

            if (i == m_cursor) {
                QColor cc = c.cursor;
                if (!focused) cc.setAlpha(110);
                // active pane: solid box around nibble/char, inactive pane: outline
                QRect hexBox(hx - 2 + (m_asciiPane ? 0 : m_nibble * m_cw), y + 2, m_asciiPane ? 2 * m_cw + 4 : m_cw + 3, m_lh - 4);
                QRect ascBox(ax - 1, y + 2, m_cw + 2, m_lh - 4);
                p.setPen(QPen(cc, 1.4));
                p.setBrush(Qt::NoBrush);
                if (m_asciiPane) {
                    p.drawRect(hexBox);
                    QColor f = cc; f.setAlpha(focused ? 90 : 40);
                    p.fillRect(ascBox, f);
                } else {
                    QColor f = cc; f.setAlpha(focused ? 90 : 40);
                    p.fillRect(hexBox, f);
                    p.drawRect(ascBox);
                }
            }
        }
    }

    // sticky header
    p.fillRect(QRect(0, 0, viewport()->width(), m_headerH), c.panel);
    p.setPen(c.border);
    p.drawLine(0, m_headerH - 1, viewport()->width(), m_headerH - 1);
    p.setPen(c.textFaint);
    p.drawText(xo + m_xAddr, m_ascent + 2, QStringLiteral("ADDRESS"));
    for (int col = 0; col < kBytesPerRow; ++col) {
        const int hx = xo + m_xHex + col * 3 * m_cw + (col >= 8 ? m_cw : 0);
        p.setPen(col == m_cursor % kBytesPerRow ? c.accent : c.textFaint);
        p.drawText(hx, m_ascent + 2, QStringLiteral("%1").arg(col, 2, 16, QChar('0')).toUpper());
    }
    p.setPen(c.textFaint);
    p.drawText(xo + m_xAscii, m_ascent + 2, QStringLiteral("ASCII"));
    // pane separators
    p.setPen(c.border);
    p.drawLine(xo + m_xHex - 10, 0, xo + m_xHex - 10, viewport()->height());
    p.drawLine(xo + m_xAscii - 10, 0, xo + m_xAscii - 10, viewport()->height());

    // minimap
    const QRect mm = minimapRect();
    p.fillRect(mm, c.input);
    if (!m_map.isEmpty() && mm.height() > 0) {
        for (int b = 0; b < m_map.size(); ++b) {
            if (!m_map[b]) continue;
            QColor col = m_map[b] == 3 ? c.danger : m_map[b] == 2 ? c.hexModified : c.accent;
            col.setAlpha(m_map[b] == 1 ? 150 : 230);
            int y0 = mm.top() + mm.height() * b / m_map.size();
            int y1 = mm.top() + mm.height() * (b + 1) / m_map.size();
            p.fillRect(QRect(mm.left() + 2, y0, mm.width() - 4, std::max(1, y1 - y0)), col);
        }
        // viewport indicator
        const int total = std::max(1, rows());
        int vy0 = mm.top() + mm.height() * first / total;
        int vy1 = mm.top() + mm.height() * std::min(total, first + visibleRows()) / total;
        QColor ind = c.text; ind.setAlpha(50);
        p.setPen(QPen(c.textMuted, 1));
        p.setBrush(ind);
        p.drawRoundedRect(QRect(mm.left(), vy0, mm.width() - 1, std::max(4, vy1 - vy0)), 2, 2);
    }
}

int HexView::hitTest(const QPoint &pos, bool *inAscii, int *nibble) const {
    if (!m_area) return -1;
    const int x = pos.x() + horizontalScrollBar()->value();
    int row = verticalScrollBar()->value() + (pos.y() - m_headerH) / m_lh;
    if (pos.y() < m_headerH) row = verticalScrollBar()->value();
    row = std::clamp(row, 0, std::max(0, rows() - 1));
    int col;
    if (x >= m_xAscii - 6) {
        *inAscii = true;
        col = (x - m_xAscii) / m_cw;
        *nibble = 0;
    } else {
        *inAscii = false;
        int rel = x - m_xHex;
        if (rel >= 8 * 3 * m_cw) rel -= m_cw;
        col = rel / (3 * m_cw);
        *nibble = (rel % (3 * m_cw)) >= m_cw ? 1 : 0;
    }
    col = std::clamp(col, 0, kBytesPerRow - 1);
    return std::min(m_area->size() - 1, row * kBytesPerRow + col);
}

void HexView::mousePressEvent(QMouseEvent *e) {
    if (!m_area) return;
    setFocus();
    if (minimapRect().contains(e->pos())) {
        m_minimapDrag = true;
        mouseMoveEvent(e);
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    bool asc; int nib;
    int i = hitTest(e->pos(), &asc, &nib);
    if (i < 0) return;
    m_asciiPane = asc;
    m_nibble = asc ? 0 : nib;
    moveCursor(i, e->modifiers() & Qt::ShiftModifier);
    m_dragging = true;
}

void HexView::mouseMoveEvent(QMouseEvent *e) {
    if (m_minimapDrag) {
        const QRect mm = minimapRect();
        double f = std::clamp(double(e->pos().y() - mm.top()) / std::max(1, mm.height()), 0.0, 1.0);
        verticalScrollBar()->setValue(int(f * rows()) - visibleRows() / 2);
        return;
    }
    if (!m_dragging) return;
    bool asc; int nib;
    int i = hitTest(e->pos(), &asc, &nib);
    if (i >= 0 && i != m_cursor) moveCursor(i, true);
}

void HexView::mouseReleaseEvent(QMouseEvent *) {
    m_dragging = false;
    m_minimapDrag = false;
}

bool HexView::viewportEvent(QEvent *e) {
    if (e->type() == QEvent::ToolTip && m_area) {
        auto *he = static_cast<QHelpEvent *>(e);
        if (minimapRect().contains(he->pos()) || he->pos().y() < m_headerH) {
            QToolTip::hideText();
            return true;
        }
        bool asc; int nib;
        int i = hitTest(he->pos(), &asc, &nib);
        if (i >= 0) QToolTip::showText(he->globalPos(), tooltipFor(i), this);
        return true;
    }
    if (e->type() == QEvent::Wheel) {
        // let the base class scroll by rows
    }
    return QAbstractScrollArea::viewportEvent(e);
}

QString HexView::tooltipFor(int i) const {
    const uint8_t v = uint8_t(m_area->data[i]);
    const auto &c = Theme::colors();
    QString state = !m_area->isDefined(i) ? tr("not loaded (erased value)")
                    : m_area->isModified(i) ? QStringLiteral("<span style='color:%1'>modified</span> (was 0x%2)")
                                                  .arg(c.hexModified.name()).arg(uint8_t(m_area->baseline[i]), 2, 16, QChar('0'))
                                            : tr("loaded");
    QString s = QStringLiteral("<b style='font-family:Consolas'>0x%1</b><br>"
                               "<span style='font-family:Consolas'>hex 0x%2 · dec %3 · bin %4</span><br>%5")
                    .arg(m_area->range.start + uint32_t(i), m_area->range.end() > 0xFFFFFF ? 8 : 6, 16, QChar('0'))
                    .arg(v, 2, 16, QChar('0')).arg(v).arg(v, 8, 2, QChar('0')).arg(state);
    if (m_area->differsFromDevice(i))
        s += QStringLiteral("<br><span style='color:%1'>%3 holds 0x%2</span>").arg(c.danger.name())
                 .arg(uint8_t(m_area->device[i]), 2, 16, QChar('0')).arg(m_otherName.isEmpty() ? tr("device") : m_otherName.toHtmlEscaped());
    return s;
}

void HexView::moveCursor(int offset, bool extend) {
    if (!m_area) return;
    offset = std::clamp(offset, 0, m_area->size() - 1);
    m_cursor = offset;
    if (!extend) m_anchor = offset;
    ensureVisible(offset);
    emitCursor();
    viewport()->update();
}

void HexView::ensureVisible(int offset) {
    int r = offset / kBytesPerRow;
    auto *sb = verticalScrollBar();
    if (r < sb->value()) sb->setValue(r);
    else if (r >= sb->value() + visibleRows()) sb->setValue(r - visibleRows() + 1);
}

void HexView::emitCursor() {
    if (!m_area) return;
    emit cursorMoved(m_area->range.start + uint32_t(m_cursor), uint8_t(m_area->data[m_cursor]));
    emit selectionChanged(m_area->range.start + uint32_t(selStart()), selLength());
}

void HexView::gotoOffset(int offset, bool select, int len) {
    if (!m_area) return;
    offset = std::clamp(offset, 0, m_area->size() - 1);
    m_anchor = offset;
    m_cursor = select ? std::min(m_area->size() - 1, offset + len - 1) : offset;
    m_nibble = 0;
    // centre the target row
    verticalScrollBar()->setValue(offset / kBytesPerRow - visibleRows() / 3);
    emitCursor();
    viewport()->update();
}

bool HexView::gotoAddress(uint32_t address) {
    if (!m_area || !m_area->range.contains(address)) return false;
    gotoOffset(int(address - m_area->range.start));
    setFocus();
    return true;
}

bool HexView::find(const QByteArray &pattern, bool backwards) {
    if (!m_area || pattern.isEmpty()) return false;
    int from = backwards ? selStart() - 1 : selStart() + (hasRangeSelection() ? 1 : 1);
    int idx = backwards ? m_area->data.lastIndexOf(pattern, from) : m_area->data.indexOf(pattern, from);
    if (idx < 0) idx = backwards ? m_area->data.lastIndexOf(pattern) : m_area->data.indexOf(pattern); // wrap
    if (idx < 0) return false;
    gotoOffset(idx, true, int(pattern.size()));
    return true;
}

void HexView::writeBytes(int offset, const QByteArray &bytes, const QString &label) {
    if (!m_area || bytes.isEmpty() || m_readOnly) return;
    QByteArray b = bytes.left(m_area->size() - offset);
    m_undo.push(new ByteEditCommand(this, offset, b, label));
}

void HexView::fillSelection(uint8_t value) {
    writeBytes(selStart(), QByteArray(selLength(), char(value)), tr("Fill"));
}

void HexView::clearSelection() {
    if (!m_area || m_readOnly) return;
    m_undo.push(new ClearCommand(this, m_area, selStart(), selLength()));
}

void HexView::copySelection(bool asCArray) {
    if (!m_area) return;
    const QByteArray d = m_area->data.mid(selStart(), selLength());
    QString out;
    if (asCArray) {
        QStringList items;
        for (char ch : d) items << QStringLiteral("0x%1").arg(uint8_t(ch), 2, 16, QChar('0')).toUpper().replace("0X", "0x");
        out = QStringLiteral("const uint8_t data[%1] = {\n").arg(d.size());
        for (int i = 0; i < items.size(); i += 12) out += "    " + items.mid(i, 12).join(", ") + ",\n";
        out += "};";
    } else {
        out = QString::fromLatin1(d.toHex(' ').toUpper());
    }
    QApplication::clipboard()->setText(out);
}

void HexView::paste() {
    if (!m_area) return;
    QString t = QApplication::clipboard()->text();
    QByteArray bytes;
    QString hexOnly = t;
    hexOnly.remove(QRegularExpression("0[xX]|[\\s,;{}]"));
    static const QRegularExpression hexRe("^[0-9A-Fa-f]+$");
    if (!m_asciiPane && hexRe.match(hexOnly).hasMatch() && hexOnly.size() % 2 == 0)
        bytes = QByteArray::fromHex(hexOnly.toLatin1());
    else
        bytes = t.toLatin1();
    writeBytes(m_cursor, bytes, tr("Paste"));
    moveCursor(std::min(m_area->size() - 1, m_cursor + int(bytes.size())), false);
}

void HexView::selectAll() {
    if (!m_area) return;
    m_anchor = 0;
    m_cursor = m_area->size() - 1;
    emitCursor();
    viewport()->update();
}

void HexView::keyPressEvent(QKeyEvent *e) {
    if (!m_area) return;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    const int page = visibleRows() * kBytesPerRow;
    switch (e->key()) {
    case Qt::Key_Left:
        if (!m_asciiPane && !shift && m_nibble == 1) { m_nibble = 0; viewport()->update(); return; }
        m_nibble = (!m_asciiPane && !shift) ? 1 : 0;
        moveCursor(m_cursor - 1, shift); return;
    case Qt::Key_Right:
        m_nibble = 0;
        moveCursor(m_cursor + 1, shift); return;
    case Qt::Key_Up: moveCursor(m_cursor - kBytesPerRow, shift); return;
    case Qt::Key_Down: moveCursor(m_cursor + kBytesPerRow, shift); return;
    case Qt::Key_PageUp: moveCursor(m_cursor - page, shift); return;
    case Qt::Key_PageDown: moveCursor(m_cursor + page, shift); return;
    case Qt::Key_Home: moveCursor(ctrl ? 0 : m_cursor - m_cursor % kBytesPerRow, shift); return;
    case Qt::Key_End: moveCursor(ctrl ? m_area->size() - 1 : m_cursor - m_cursor % kBytesPerRow + kBytesPerRow - 1, shift); return;
    case Qt::Key_Tab: m_asciiPane = !m_asciiPane; m_nibble = 0; viewport()->update(); return;
    case Qt::Key_Delete: clearSelection(); return;
    default: break;
    }
    if (ctrl) {
        if (e->key() == Qt::Key_C) { copySelection(shift); return; }
        if (e->key() == Qt::Key_V) { paste(); return; }
        if (e->key() == Qt::Key_A) { selectAll(); return; }
        QAbstractScrollArea::keyPressEvent(e);
        return;
    }
    const QString t = e->text();
    if (t.isEmpty()) { QAbstractScrollArea::keyPressEvent(e); return; }
    const QChar ch = t[0];
    if (m_asciiPane) {
        if (ch.unicode() >= 0x20 && ch.unicode() < 0x7f) {
            writeBytes(m_cursor, QByteArray(1, char(ch.unicode())), tr("Type"));
            moveCursor(m_cursor + 1, false);
        }
        return;
    }
    bool ok;
    int nib = QString(ch).toInt(&ok, 16);
    if (!ok) { QAbstractScrollArea::keyPressEvent(e); return; }
    uint8_t v = uint8_t(m_area->data[m_cursor]);
    if (!m_area->isDefined(m_cursor)) v = 0;
    v = m_nibble == 0 ? uint8_t((nib << 4) | (v & 0x0f)) : uint8_t((v & 0xf0) | nib);
    m_anchor = m_cursor;
    writeBytes(m_cursor, QByteArray(1, char(v)), tr("Type"));
    if (m_nibble == 0) { m_nibble = 1; viewport()->update(); emitCursor(); }
    else { m_nibble = 0; moveCursor(m_cursor + 1, false); }
}

void HexView::focusInEvent(QFocusEvent *e) { viewport()->update(); QAbstractScrollArea::focusInEvent(e); }
void HexView::focusOutEvent(QFocusEvent *e) { viewport()->update(); QAbstractScrollArea::focusOutEvent(e); }

} // namespace ast
