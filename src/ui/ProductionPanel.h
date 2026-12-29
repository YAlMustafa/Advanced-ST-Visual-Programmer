#pragma once
#include "app/Session.h"
#include <QWidget>

class QLabel;
class QListWidget;
class QPushButton;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

namespace ast {

/// Production mode: one-key programming with pass/fail counters, yield and
/// automatic serial-number injection.
class ProductionPanel : public QWidget {
    Q_OBJECT
public:
    explicit ProductionPanel(Session *session, QWidget *parent = nullptr);
    void recordResult(bool ok, qint64 ms, const QString &detail);
    void refreshSerial();
    void setBusy(bool busy);
    void refreshTheme();
    /// Auto mode state shown in the panel. tone: 0 neutral, 1 ok/pass, 2 fail, 3 busy.
    void setAutoMode(bool on);
    void setAutoStatus(const QString &text, int tone);

signals:
    void runRequested();
    void autoModeToggled(bool on);

private:
    void updateCounters();
    Session *m_session;
    QLabel *m_pass, *m_fail, *m_yield, *m_last;
    QListWidget *m_history;
    QPushButton *m_run, *m_auto;
    QLabel *m_autoStatus;
    QCheckBox *m_serEnable;
    QComboBox *m_serArea, *m_serEndian;
    QLineEdit *m_serAddr, *m_serNext;
    QSpinBox *m_serBytes, *m_serStep;
    int m_nPass = 0, m_nFail = 0;
    bool m_updating = false;
};

} // namespace ast
