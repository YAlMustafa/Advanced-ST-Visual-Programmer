#pragma once
#include "Engine.h"
#include "core/MemoryArea.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace ast {

class EmptyState;
class HexView;

/// Reads, edits, compares and saves any memory of the device.
class MemoryPage32 : public QWidget {
    Q_OBJECT
public:
    explicit MemoryPage32(Engine *engine, QWidget *parent = nullptr);
    void read();
    void readRange(uint32_t addr, uint32_t size);
    HexView *view() const { return m_view; }
    void focusFind();
    void focusAddress();
    void saveAs();
    void compareWith();

signals:
    void message(int level, const QString &text);
    void wholeFlashRequested();

private:
    void refreshRegions();
    void showData(uint32_t addr, const QByteArray &data);
    void compareImage(const Image &img, const QString &name);
    void writeChanges();
    void nextDifference();
    void liveTick();
    void updateInfo();
    void updateButtons();
    void find(bool backwards);
    Engine *m_engine;
    MemoryArea m_area;
    HexView *m_view;
    EmptyState *m_empty;
    QComboBox *m_region;
    QLineEdit *m_addr, *m_size, *m_find;
    QPushButton *m_read, *m_write, *m_save, *m_compare, *m_next;
    QCheckBox *m_live;
    QLabel *m_info, *m_state;
    QTimer m_liveTimer;
    int m_differences = -1;
};

} // namespace ast
