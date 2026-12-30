#pragma once
#include "app/JobRunner.h"
#include "app/Session.h"
#include <QHash>
#include <QMainWindow>
#include <functional>

class QTabWidget;
class QLabel;
class QProgressBar;
class QPushButton;
class QMenu;
class QDockWidget;

namespace ast {

class ActionPanel;
class MemoryPage;
class OptionBytesView;
class TargetPanel;
class ProductionPanel;
class LogView;
class CommandPalette;
class Stm8Target;
class HexView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    /// Used by --demo: load sample data and run a simulated program & verify.
    void runDemo(std::function<void()> then);
    void showTab(int i);
    void openPath(const QString &path, int target = -1);
    void setPersistSettings(bool on) { m_persist = on; }
    void setStopOnVerifyFail(bool stop);
    void selectDevice(const QString &name) { m_session.setDevice(name); }
    void selectProbe(const QString &id);
    void startAutoMode() { setAutoMode(true); }
    void toggleTheme();

signals:
    void themeChanged();
    void stm32ProjectOpened(const QString &path);

protected:
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    /// Body of a target operation. Set `deferredError` to report a failure (e.g. verify
    /// differences) without aborting: the rest of the body and reset & run still happen.
    using TargetBody = std::function<void(Stm8Target &, OpContext &, QString &deferredError)>;

    void buildActions();
    void buildMenus();
    void buildToolbar();
    void buildDocks();
    void buildStatusBar();
    QAction *act(const QString &cat, const QString &text, const QString &icon, const QKeySequence &key,
                 const std::function<void()> &fn, const QString &tip = {});
    void refreshIcons();
    void updateTitle();
    void updateActions();
    void refreshAll();
    void loadSettings();
    void saveSettings();
    void addRecent(const QString &path);
    void rebuildRecentMenu();

    HexView *currentHex() const;
    AreaKind currentArea() const;
    QVector<AreaKind> selectedAreas() const;
    void log(LogLevel l, const QString &m);
    void toast(const QString &msg, LogLevel level = LogLevel::Info);

    // file commands
    void newProject();
    void openFileDialog(int target = -1);
    void saveAreaDialog(AreaKind k);
    void openProjectDialog();
    void saveProject(bool saveAs);

    // target operations
    bool runOnTarget(const QString &title, TargetBody body, std::function<void(bool)> done, bool runAfter);
    void readAreas(QVector<AreaKind> kinds);
    void programAreas(QVector<AreaKind> kinds, bool fullSequence);
    void verifyAreas(QVector<AreaKind> kinds);
    void eraseAreas(QVector<AreaKind> kinds);
    void blankCheckAreas(QVector<AreaKind> kinds);
    void removeProtection();
    void testConnection();
    /// Show the first area with verify differences and select the first differing range.
    void revealDifferences();

    // auto mode: program every chip that gets connected, one after another
    enum class AutoState { Off, Armed, Confirming, Programming, WaitRemoval };
    void setAutoMode(bool on);
    void autoPoll();
    void autoOnPoll(bool present, const QString &probeError);
    void autoJobFinished(bool ok);
    void waitForAutoPoll();

    Session m_session;
    JobRunner m_jobs;
    QTabWidget *m_tabs = nullptr;
    MemoryPage *m_pages[2] = {nullptr, nullptr};
    OptionBytesView *m_options = nullptr;
    TargetPanel *m_target = nullptr;
    ActionPanel *m_action = nullptr;
    QAction *m_toolbarGo = nullptr;
    ProductionPanel *m_production = nullptr;
    LogView *m_log = nullptr;
    CommandPalette *m_palette = nullptr;
    QDockWidget *m_targetDock = nullptr, *m_logDock = nullptr, *m_prodDock = nullptr;
    QLabel *m_statusMsg = nullptr, *m_cursorInfo = nullptr, *m_deviceInfo = nullptr, *m_progressLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_cancel = nullptr;
    QMenu *m_recentMenu = nullptr;
    QStringList m_recent;
    QString m_lastDir;
    QList<QAction *> m_allActions;
    QHash<QAction *, QString> m_iconNames;
    QHash<QString, QAction *> m_actions;
    bool m_productionRun = false;
    bool m_dark = true;
    bool m_persist = true;
    bool m_unlockOnce = false; // next program run may remove read-out protection (user confirmed)
    QByteArray m_protectConfirmed; // option bytes the user already agreed to program with protection on
    AutoState m_autoState = AutoState::Off;
    class QTimer *m_autoTimer = nullptr;
    bool m_autoPolling = false;
    bool m_autoSim = false; // auto mode runs on the simulator (made obvious in the panel)
    int m_autoHits = 0, m_autoMisses = 0;
};

} // namespace ast
