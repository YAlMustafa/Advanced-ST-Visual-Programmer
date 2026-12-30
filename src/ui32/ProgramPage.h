#pragma once
#include "Engine.h"
#include "stm32/ProgramJob.h"
#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QFileSystemWatcher;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTimer;

namespace ast {

class Disclosure;
class EmptyState;
class SectorMap;

/// Files to program, options and the sector map.
class ProgramPage : public QWidget {
    Q_OBJECT
public:
    explicit ProgramPage(Engine *engine, QWidget *parent = nullptr);
    void addFile(const QString &path);
    const QVector<stm32::FirmwareFile> &files() const { return m_files; }
    /// Reads changed files again and collects everything. Throws LinkError.
    stm32::ProgramJob job();
    void setOptionBytes(const QString &text);
    /// What would be programmed, in a few words. Empty when there is nothing.
    QString summary() const;
    void setDropHighlight(bool on);
    void refreshTheme();
    void loadSettings();
    void saveSettings() const;
    /// Files, options and option bytes for a project. An empty object gives an empty page with the usual options.
    QJsonObject toJson() const;
    void fromJson(const QJsonObject &o);
    QString externalLoader() const { return m_loader; }
    void setBusy(bool busy);
    void refreshPlan();

signals:
    void addFilesRequested();
    void programRequested();
    void externalLoaderRequested();
    void message(int level, const QString &text);
    void filesChanged();
    void externalLoaderChanged(const QString &path);

public slots:
    void setExternalLoader(const QString &path);

private:
    struct Setting { const char *key; QCheckBox *box; bool usual; };
    QVector<Setting> settings() const;
    void rebuildTable();
    void removeSelected();
    void watch();
    void updateSummary();
    Engine *m_engine;
    QVector<stm32::FirmwareFile> m_files;
    QTableWidget *m_table;
    EmptyState *m_empty;
    Disclosure *m_more;
    QWidget *m_mapBox;
    QLabel *m_loaderName;
    QCheckBox *m_eraseChip, *m_skipSame, *m_verify, *m_keepRest, *m_run, *m_auto, *m_unprotect, *m_readback;
    QLineEdit *m_options;
    QPushButton *m_addFile, *m_removeFile, *m_loaderClear;
    SectorMap *m_map;
    QFileSystemWatcher *m_watcher;
    QTimer *m_changed;
    QString m_loader;
    bool m_updating = false;
};

} // namespace ast
