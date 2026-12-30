#pragma once
#include "Engine.h"
#include "stm32/ProgramJob.h"
#include <QHash>
#include <QMainWindow>

class QDockWidget;
class QLabel;
class QMenu;
class QProgressBar;
class QPushButton;
class QTabWidget;

namespace ast {

class ActionPanel;
class CommandPalette;
class ConnectPanel;
class CorePage;
class LogView;
class MemoryPage32;
class OptionsPage;
class ProductionPage;
class ProgramPage;
class TracePage;

/// The STM32 workspace.
class Stm32Window : public QMainWindow {
    Q_OBJECT
public:
    explicit Stm32Window(QWidget *parent = nullptr);
    void setPersistSettings(bool on) { m_persist = on; }
    /// A firmware file is added, a project replaces everything. Projects of the other workspace are passed on.
    void openPath(const QString &path);
    void newProject();
    bool saveProject(const QString &path);
    QString projectPath() const { return m_project; }
    void showTab(int i);
    bool selectConnection(const QString &idOrName);
    void setSimulatedDevice(int id);
    void applyTheme();
    /// Searches for probes and ports in the background.
    void rescan();
    /// Simulated device and firmware for screenshots.
    void runDemo(std::function<void()> then);
    Engine *engine() const { return m_engine; }
    void programNow(bool production = false, bool *started = nullptr);

signals:
    void themeToggleRequested();
    void quitRequested();
    void stm8ProjectOpened(const QString &path);

protected:
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    QAction *act(const QString &key, const QString &category, const QString &text, const QString &icon, const QKeySequence &shortcut, std::function<void()> fn, const QString &tip = {});
    void buildActions();
    void buildMenus();
    void buildToolbar();
    void buildStatusBar();
    void updateActions();
    void updateTitle();
    void log(int level, const QString &m);
    void toast(const QString &m, int level);
    void connectTarget();
    void prepareConnection();
    bool ensureTarget();                 // a connection is chosen; the engine connects by itself
    void removeProtection();
    void eraseChip();
    void eraseUsedSectors();
    void blankCheck();
    void verifyFiles();
    void readWholeFlash();
    void openFiles();
    void openProjectDialog();
    void saveProjectDialog(bool saveAs);
    void openProject(const QString &path);
    void applyProject(const QJsonObject &o, const QString &path);
    void addRecent(const QString &path);
    void rebuildRecentMenu();
    void updateProjectSerial();
    void chooseExternalLoader();
    void loadSettings();
    void saveSettings();

    Engine *m_engine;
    QTabWidget *m_tabs;
    ProgramPage *m_program;
    MemoryPage32 *m_memory;
    OptionsPage *m_options;
    CorePage *m_core;
    TracePage *m_trace;
    ProductionPage *m_production;
    ConnectPanel *m_connect;
    ActionPanel *m_action;
    QAction *m_toolbarGo;
    QString m_done;                      // what the running job achieved, for the panel
    LogView *m_log;
    CommandPalette *m_palette;
    QDockWidget *m_connectDock, *m_logDock;
    QLabel *m_statusMsg, *m_progressText, *m_device;
    QProgressBar *m_progress;
    QPushButton *m_cancel;
    QHash<QString, QAction *> m_actions;
    QHash<QAction *, QString> m_iconNames;
    QList<QAction *> m_allActions;
    QString m_lastDir, m_project;
    QStringList m_recent;
    QMenu *m_recentMenu = nullptr;
    QStringList m_externalLoaders;
    bool m_persist = true, m_scanning = false, m_scanAgain = false, m_listStale = false;
};

} // namespace ast
