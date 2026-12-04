#pragma once
#include "app/Session.h"
#include <QWidget>
#include <functional>

class QLabel;
class QTableWidget;
class QGridLayout;
class QFrame;

namespace ast {

class OptionBytesView : public QWidget {
    Q_OBJECT
public:
    explicit OptionBytesView(Session *session, QWidget *parent = nullptr);
    void rebuild();         // device changed
    void refreshValues();   // buffer changed

signals:
    void readRequested();
    void programRequested();
    void verifyRequested();

private:
    void commit(const std::function<void(QByteArray &)> &change, bool fixComp = true);

    Session *m_session;
    QWidget *m_cards = nullptr;
    QGridLayout *m_grid = nullptr;
    QTableWidget *m_table = nullptr;
    QLabel *m_compStatus = nullptr, *m_ropStatus = nullptr, *m_devStatus = nullptr;
    QFrame *m_banner = nullptr;
    QLabel *m_bannerText = nullptr;
    QVector<std::function<void()>> m_updaters;
    bool m_updating = false;
};

} // namespace ast
