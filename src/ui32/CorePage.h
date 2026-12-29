#pragma once
#include "Engine.h"
#include <QWidget>

class QLabel;
class QPushButton;
class QTableWidget;

namespace ast {

class EmptyState;

/// Core control: state, registers and an explanation of faults.
class CorePage : public QWidget {
    Q_OBJECT
public:
    explicit CorePage(Engine *engine, QWidget *parent = nullptr);
    enum Action { Halt, Run, Step, Reset, ResetHalt };
    void perform(Action a);

signals:
    void message(int level, const QString &text);
    void connectRequested();

private:
    void refresh();
    void show(const stm32::CoreState &s);
    void updateButtons();
    Engine *m_engine;
    QTableWidget *m_regs;
    EmptyState *m_empty;
    QWidget *m_body;
    QLabel *m_state, *m_fault, *m_hint;
    QPushButton *m_buttons[5];
    QTimer m_timer;
    QVector<uint32_t> m_last;
    bool m_updating = false, m_halted = false;
};

} // namespace ast
