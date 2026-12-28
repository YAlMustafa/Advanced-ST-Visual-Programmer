#pragma once
#include "hw/SwimLink.h"
#include <QDateTime>
#include <QWidget>

class QPlainTextEdit;
class QComboBox;
class QLabel;

namespace ast {

class LogView : public QWidget {
    Q_OBJECT
public:
    explicit LogView(QWidget *parent = nullptr);
    void append(LogLevel level, const QString &msg);
    void clear();
    /// Draws all lines again, for example after a theme change.
    void refresh() { render(); }
    QString plainText() const;

private:
    struct Entry { QDateTime time; LogLevel level; QString msg; };
    void render();
    bool visible(const Entry &e) const;
    QString html(const Entry &e) const;

    QPlainTextEdit *m_text;
    QComboBox *m_filter;
    QLabel *m_counts;
    QVector<Entry> m_entries;
    int m_errors = 0, m_warnings = 0;
};

} // namespace ast
