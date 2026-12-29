#pragma once
// Building blocks that the STM8 and the STM32 workspace share, so that both look and work the same.
#include <QFrame>
#include <QSet>
#include <QWidget>

class QAction;
class QLabel;
class QDockWidget;
class QHBoxLayout;
class QProgressBar;
class QPushButton;
class QToolButton;
class QVBoxLayout;

namespace ast {

/// The one main button of a workspace. It stays in place on every page, says what is still missing,
/// shows the progress while something runs (and is the Cancel button then), and the result afterwards.
class ActionPanel : public QWidget {
    Q_OBJECT
public:
    explicit ActionPanel(const QString &text, const QString &tip, QWidget *parent = nullptr);
    /// Shown while nothing runs. With `possible` off the hint says what to do first.
    void setReady(bool possible, const QString &hint);
    void begin(const QString &title);
    /// `total` 0: unknown.
    void setProgress(qint64 done, qint64 total, const QString &text);
    /// Ends the busy state. An empty text goes back to the hint. The result stays until clearResult().
    void end(bool ok, const QString &text = {});
    void showProblem(const QString &text);
    void clearResult();
    void cancelling();
    bool isBusy() const { return m_busy; }
    QPushButton *button() const { return m_button; }
    void refreshTheme() { render(); }

signals:
    void triggered();
    void cancelRequested();
    void detailsRequested();

private:
    void render();
    QLabel *m_text;
    QProgressBar *m_bar;
    QPushButton *m_button, *m_details;
    QString m_label, m_tip, m_hint, m_result;
    bool m_possible = true, m_busy = false, m_ok = true;
};

/// Seldom used settings behind one line. The line tells which of them differ from the usual.
class Disclosure : public QWidget {
    Q_OBJECT
public:
    explicit Disclosure(const QString &title, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_layout; }
    void setSummary(const QString &text, bool attention = false);
    void setOpen(bool on);
    bool isOpen() const;
    void refreshTheme();

private:
    QToolButton *m_head;
    QLabel *m_summary;
    QWidget *m_body;
    QVBoxLayout *m_layout;
};

/// Fills a page that has nothing to show yet: what it is for, and the button that gets on with it.
class EmptyState : public QFrame {
    Q_OBJECT
public:
    EmptyState(const QString &icon, const QString &title, const QString &text, const QString &button = {}, QWidget *parent = nullptr);
    void setText(const QString &text);
    void setButton(const QString &text, bool visible);
    /// A second, less prominent way on.
    QPushButton *addLink(const QString &text);
    /// Dashed frame for files that can be dropped, highlighted while they are held above the window.
    void setDropZone(bool on, bool hot = false);
    void refreshTheme();

signals:
    void clicked();

private:
    QString m_iconName;
    QLabel *m_icon, *m_text;
    QPushButton *m_button = nullptr;
};

/// A row whose less important widgets disappear when the window is too narrow for all of them.
class FittingRow : public QWidget {
    Q_OBJECT
public:
    explicit FittingRow(QWidget *parent = nullptr);
    QHBoxLayout *row() const { return m_row; }
    /// The first one goes first.
    void setOptional(const QList<QWidget *> &widgets) { m_optional = widgets; fit(); }
    /// For the optional ones in place of setVisible().
    void setWanted(QWidget *w, bool on);
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *e) override;
    bool event(QEvent *e) override;

private:
    void fit();
    QHBoxLayout *m_row;
    QList<QWidget *> m_optional;
    QSet<QWidget *> m_unwanted;
    bool m_fitting = false;
};

/// Dock title without the tiny frames that the style draws around its buttons.
void setDockTitle(QDockWidget *dock);

/// Every shortcut of a workspace, by menu.
void showShortcuts(QWidget *parent, const QList<QAction *> &actions, const QList<QPair<QString, QString>> &more = {});
/// Opens the guide in the browser.
void openGuide(bool stm32);

} // namespace ast
