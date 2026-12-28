#pragma once
#include "Engine.h"
#include "stm32/Swo.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace ast {

/// printf output of the firmware over the SWO pin (ITM stimulus ports).
class TracePage : public QWidget {
    Q_OBJECT
public:
    explicit TracePage(Engine *engine, QWidget *parent = nullptr);

private:
    void start();
    void stop();
    void poll();
    void updateButtons();
    Engine *m_engine;
    QDoubleSpinBox *m_clock;
    QComboBox *m_rate, *m_port;
    QCheckBox *m_time;
    QPushButton *m_start;
    QPlainTextEdit *m_text;
    QLabel *m_state;
    QTimer m_timer;
    stm32::ItmDecoder m_decoder;
    bool m_running = false, m_lineStart = true;
    qint64 m_received = 0;
};

} // namespace ast
