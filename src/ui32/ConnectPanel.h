#pragma once
#include "Engine.h"
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;

namespace ast {

class Disclosure;

/// Choice of the connection with its settings, and what is known about the connected device.
class ConnectPanel : public QWidget {
    Q_OBJECT
public:
    explicit ConnectPanel(Engine *engine, QWidget *parent = nullptr);
    void setConnections(const QVector<stm32::ConnectionInfo> &list);
    void setDevices(const QVector<stm32::DeviceInfo> &devices);
    const stm32::ConnectionInfo *current() const;
    bool select(const QString &idOrName);
    void setSimulatedDevice(int id);
    stm32::ConnectSettings settings() const;
    void loadSettings();
    void saveSettings() const;
    /// The settings of the connection for a project, but not which probe or port is used.
    QJsonObject toJson() const;
    void fromJson(const QJsonObject &o);
    void refreshState();
    /// `connecting`: the connection could not be made, so other settings may help.
    void setError(const QString &text, bool connecting = false);

signals:
    void connectRequested();
    void disconnectRequested();
    void rescanRequested();
    void unprotectRequested();
    void selectionChanged();

private:
    void kindChanged();
    void refreshDevice();
    void updateSummary();
    Engine *m_engine;
    QVector<stm32::ConnectionInfo> m_list;
    QString m_wanted;                       // remembered selection, may not be connected right now
    QComboBox *m_conn, *m_port, *m_speed, *m_mode, *m_reset, *m_ap;
    QComboBox *m_baud, *m_lines, *m_hint, *m_sim;
    QLineEdit *m_bridge;
    QWidget *m_debugBox, *m_uartBox, *m_hintBox, *m_bridgeBox, *m_simBox;
    QLabel *m_kindHint, *m_state, *m_name, *m_details, *m_prot;
    QPushButton *m_connect, *m_unprotect, *m_refresh, *m_trySim;
    Disclosure *m_settings;
    QWidget *m_card;
    QString m_error;
    bool m_connectFailed = false;
    int m_wantedHint = 0;
};

} // namespace ast
