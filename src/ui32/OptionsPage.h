#pragma once
#include "Engine.h"
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace ast {

class EmptyState;

/// Option bytes of the connected device, by name, with plain explanations.
class OptionsPage : public QWidget {
    Q_OBJECT
public:
    explicit OptionsPage(Engine *engine, QWidget *parent = nullptr);
    void read();
    /// Set before showing the page for the first time after a connection.
    void readIfNeeded();
    static bool confirm(QWidget *parent, const QStringList &changes, const QStringList &permanent);

signals:
    void useWhenProgramming(const QString &text);
    void message(int level, const QString &text);
    void connectRequested();

protected:
    void showEvent(QShowEvent *e) override;

private:
    void rebuild();
    void edited(int index, uint32_t value);
    void apply();
    void updateButtons();
    void filter(const QString &text);
    QString valueText(const stm32::OptionItem &i, uint32_t v) const;
    Engine *m_engine;
    QVector<stm32::OptionItem> m_items;
    stm32::OptionChanges m_changes;
    QTreeWidget *m_tree;
    QHash<int, QTreeWidgetItem *> m_rows;
    QLineEdit *m_filter;
    QPushButton *m_read, *m_apply, *m_discard, *m_use;
    QLabel *m_hint;
    EmptyState *m_empty;
    bool m_fresh = false;
};

} // namespace ast
