#pragma once
#include "core/MemoryArea.h"
#include <QAbstractScrollArea>
#include <QUndoStack>

namespace ast {

/// Fast custom-painted hex editor for one MemoryArea.
///  * virtualised painting (only visible rows), 16 bytes per row, hex + ASCII panes
///  * keyboard & mouse selection, nibble editing, paste, fill, undo/redo
///  * colours: undefined (dim), modified (amber), device mismatch (red), selection
///  * overview minimap on the right edge (click to jump)
class HexView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit HexView(QWidget *parent = nullptr);

    void setArea(MemoryArea *area);
    MemoryArea *area() const { return m_area; }
    QUndoStack *undoStack() { return &m_undo; }

    int cursor() const { return m_cursor; }
    int selStart() const { return std::min(m_anchor, m_cursor); }
    int selLength() const { return std::abs(m_cursor - m_anchor) + 1; }
    bool hasRangeSelection() const { return m_anchor != m_cursor; }

    void gotoOffset(int offset, bool select = false, int len = 1);
    bool gotoAddress(uint32_t address);
    /// Search forward from the cursor; returns false if not found.
    bool find(const QByteArray &pattern, bool backwards = false);
    void fillSelection(uint8_t value);
    void clearSelection();          // mark as undefined/erased
    void copySelection(bool asCArray = false);
    void paste();
    void selectAll();
    /// Apply a byte replacement through the undo stack.
    void writeBytes(int offset, const QByteArray &bytes, const QString &label);
    void refresh();                 // after external buffer change
    void refreshRange(int offset, int len); // after a small change
    /// What the area is compared with, for the tool tip (default: the device).
    void setOtherName(const QString &n) { m_otherName = n; }
    void setReadOnly(bool on) { m_readOnly = on; }
    int firstVisibleOffset() const;
    int visibleBytes() const { return visibleRows() * kBytesPerRow; }

signals:
    void cursorMoved(uint32_t address, int value);
    void selectionChanged(uint32_t start, int length);
    void edited();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    bool viewportEvent(QEvent *) override;
    void focusInEvent(QFocusEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
    void changeEvent(QEvent *) override;

private:
    friend class ByteEditCommand;
    void updateMetrics();
    void updateScroll();
    int rows() const;
    int visibleRows() const;
    int hitTest(const QPoint &pos, bool *inAscii, int *nibble) const;
    void moveCursor(int offset, bool extend);
    void ensureVisible(int offset);
    void emitCursor();
    void rebuildMinimap(int offset = 0, int len = -1); // only the part that changed
    QRect minimapRect() const;
    QString tooltipFor(int offset) const;

    MemoryArea *m_area = nullptr;
    QUndoStack m_undo;
    QFont m_font;
    int m_cw = 8, m_lh = 18, m_ascent = 12;
    int m_xAddr = 0, m_xHex = 0, m_xAscii = 0, m_headerH = 0;
    int m_cursor = 0, m_anchor = 0;
    int m_nibble = 0;               // 0 = high nibble, 1 = low
    bool m_asciiPane = false;
    bool m_dragging = false;
    bool m_readOnly = false;
    QString m_otherName;
    bool m_minimapDrag = false;
    QVector<uint8_t> m_map;         // minimap state per bucket
    static constexpr int kBytesPerRow = 16;
    static constexpr int kMinimapW = 12;
};

} // namespace ast
