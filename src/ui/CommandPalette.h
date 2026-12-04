#pragma once
#include <QDialog>
#include <QList>

class QAction;
class QLineEdit;
class QListWidget;

namespace ast {

/// VS Code-style command palette: type to filter every action, Enter to run.
class CommandPalette : public QDialog {
    Q_OBJECT
public:
    explicit CommandPalette(QWidget *parent = nullptr);
    void setActions(const QList<QAction *> &actions) { m_actions = actions; }
    void popup();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void filter(const QString &text);
    void runCurrent();

    QLineEdit *m_edit;
    QListWidget *m_list;
    QList<QAction *> m_actions;
};

} // namespace ast
