#pragma once
#include "app/Session.h"
#include <QWidget>

class QComboBox;
class QLabel;
class QCheckBox;
class QPushButton;

namespace ast {

class Disclosure;

class TargetPanel : public QWidget {
    Q_OBJECT
public:
    explicit TargetPanel(Session *session, QWidget *parent = nullptr);
    void refreshProbes();
    void refreshDevice();
    void refreshSequence();
    void setConnectionInfo(const QString &html, int state /*0 unknown,1 ok,2 error*/, bool isProtected = false);
    void setMoreOpen(bool on);
    bool moreOpen() const;
    void setBusy(bool busy);

signals:
    void refreshProbesRequested();
    void testConnectionRequested();
    void sequenceChanged();
    void unprotectRequested();

private:
    void updateSummary();
    Session *m_session;
    QComboBox *m_probe, *m_device;
    QLabel *m_probeInfo, *m_conn, *m_devFamily, *m_devLine, *m_devSpecs;
    QCheckBox *m_area[AreaCount];
    QCheckBox *m_erase, *m_blank, *m_verify, *m_run, *m_hs, *m_autoUnprotect;
    QComboBox *m_onDiff;
    QPushButton *m_test, *m_unlock;
    Disclosure *m_more;
    bool m_updating = false;
};

} // namespace ast
