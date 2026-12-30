#pragma once
#include "Engine.h"
#include "stm32/ProgramJob.h"
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace ast {

/// Programs one board after another: counters, serial numbers and automatic start when a board is connected.
class ProductionPage : public QWidget {
    Q_OBJECT
public:
    explicit ProductionPage(Engine *engine, QWidget *parent = nullptr);
    /// Adds the serial number to the job; throws LinkError.
    void prepare(stm32::ProgramJob &job) const;
    /// Called after every job this page asked for.
    void jobFinished(bool ok, const QString &error, qint64 ms);
    void setAuto(bool on);
    bool autoMode() const { return m_state != State::Off; }
    void loadSettings();
    void saveSettings() const;
    /// The serial number settings for a project.
    QJsonObject toJson() const;
    void fromJson(const QJsonObject &o);

signals:
    /// The window runs its program job and calls jobFinished(); started = false when nothing could start.
    void programRequested(bool *started);
    void message(int level, const QString &text);
    /// A serial number was used: the next one has to be remembered.
    void serialUsed();

private:
    enum class State { Off, Waiting, Programming, Removal };
    void tick();
    void program();
    void status(const QString &text, int tone);
    void updateCounters();
    stm32::SerialNumber serial() const;
    Engine *m_engine;
    State m_state = State::Off;
    QTimer m_timer;
    int m_misses = 0, m_pass = 0, m_fail = 0;
    QByteArray m_lastUid;
    QLabel *m_passL, *m_failL, *m_yieldL, *m_status;
    QPushButton *m_go, *m_auto;
    QCheckBox *m_ser;
    QLineEdit *m_serAddr, *m_serNext;
    QSpinBox *m_serBytes, *m_serStep;
    QComboBox *m_serFormat;
    QListWidget *m_history;
};

} // namespace ast
