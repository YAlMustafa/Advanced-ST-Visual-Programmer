#pragma once
#include "app/Session.h"
#include "HexView.h"
#include <QWidget>

class QLabel;
class QLineEdit;
class QComboBox;
class QProgressBar;

namespace ast {

class EmptyState;
class FittingRow;

class MemoryPage : public QWidget {
    Q_OBJECT
public:
    MemoryPage(Session *session, AreaKind kind, QWidget *parent = nullptr);
    HexView *view() const { return m_view; }
    AreaKind kind() const { return m_kind; }
    void refresh();
    void focusGoto();
    void focusFind();
    void fillDialog();
    void setDropHighlight(bool on);

signals:
    void openRequested();
    void loadRequested(ast::AreaKind);
    void saveRequested(ast::AreaKind);
    void readRequested(ast::AreaKind);
    void programRequested(ast::AreaKind);
    void verifyRequested(ast::AreaKind);
    void status(const QString &msg);

private:
    void doFind(bool backwards);
    void doGoto();

    Session *m_session;
    AreaKind m_kind;
    HexView *m_view;
    QLabel *m_title, *m_range, *m_file, *m_used, *m_modified, *m_mismatch, *m_sum, *m_crc;
    QProgressBar *m_usage;
    QLineEdit *m_goto, *m_find;
    QComboBox *m_findMode;
    QWidget *m_frame;
    FittingRow *m_headRow, *m_statsRow;
    EmptyState *m_empty;
    QList<QWidget *> m_tools;             // useless while the memory is empty
    bool m_manual = false;                // the user wants to type into the empty memory
};

} // namespace ast
