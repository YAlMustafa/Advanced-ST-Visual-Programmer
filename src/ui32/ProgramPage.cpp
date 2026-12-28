#include "ProgramPage.h"
#include "SectorMap.h"
#include "Ui.h"
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGridLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QScrollArea>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace ast {

using namespace stm32;

ProgramPage::ProgramPage(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    // ------------------------------------------------------------------ files
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr("Firmware"));
    title->setObjectName("h1");
    auto *add = ui::button("open", tr("Add files…"), tr("HEX, S19, BIN, ELF/AXF (Ctrl+O). Files can also be dropped on the window."), "plain");
    m_removeFile = ui::button("clear", tr("Remove"), tr("Take the selected files off the list"));
    head->addWidget(title);
    head->addStretch();
    head->addWidget(m_removeFile);
    head->addWidget(add);
    root->addLayout(head);

    m_table = new QTableWidget(0, 5);
    m_table->setHorizontalHeaderLabels({tr("File"), tr("Address"), tr("Data"), tr("Format"), tr("Folder")});
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(32);
    m_table->setShowGrid(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(0, 260);
    m_table->setColumnWidth(1, 110);
    m_table->setColumnWidth(2, 100);
    m_table->setColumnWidth(3, 130);
    m_table->setMinimumHeight(110);
    m_table->setMaximumHeight(190);
    root->addWidget(m_table);
    m_empty = new QLabel(tr("Drop firmware files here, or press Ctrl+O.\nHEX, S19, BIN and ELF files, several at once if you like."));
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setMinimumHeight(110);
    m_empty->setObjectName("muted");
    root->addWidget(m_empty);

    // ------------------------------------------------------------------ options
    auto *card = ui::card();
    auto *grid = new QGridLayout(card);
    grid->setContentsMargins(14, 10, 14, 12);
    grid->setHorizontalSpacing(28);
    grid->setVerticalSpacing(4);
    auto check = [&](const QString &text, const QString &tip, bool on, int row, int col) {
        auto *b = new QCheckBox(text);
        b->setToolTip(tip);
        b->setChecked(on);
        grid->addWidget(b, row, col);
        return b;
    };
    m_skipSame = check(tr("Write only what changed"), tr("Sectors that already hold the right data are neither erased nor written. Much faster and saves flash wear."), true, 0, 0);
    m_verify = check(tr("Verify"), tr("Compares the flash with the file after programming"), true, 1, 0);
    m_run = check(tr("Start the firmware when done"), tr("Resets the device after programming"), true, 2, 0);
    m_eraseChip = check(tr("Erase the whole chip first"), tr("Also removes data outside the file. Slower than writing only what changed."), false, 0, 1);
    m_keepRest = check(tr("Keep other data in shared sectors"), tr("When a file covers a sector only partly, the rest of that sector is read first and written back."), false, 1, 1);
    m_readback = check(tr("Verify byte by byte"), tr("Reads everything back instead of comparing checksums calculated by the device"), false, 2, 1);
    m_auto = check(tr("Program again when a file changes"), tr("For development: every new build is written as soon as the compiler is finished"), false, 0, 2);
    m_unprotect = check(tr("Remove read-out protection if set"), tr("The device erases its whole flash when level 1 is removed"), false, 1, 2);
    auto *optRow = new QHBoxLayout;
    m_options = new QLineEdit;
    m_options->setPlaceholderText(tr("none, or for example RDP=0xBB, BOR_LEV=2"));
    m_options->setToolTip(tr("Written after the firmware, if the device has other values. The names are listed on the option bytes page."));
    optRow->addWidget(new QLabel(tr("Option bytes")));
    optRow->addWidget(m_options, 1);
    grid->addLayout(optRow, 3, 0, 1, 2);
    auto *extRow = new QHBoxLayout;
    m_loaderName = ui::muted(tr("none"));
    auto *choose = ui::button("memory", tr("External memory…"), tr("Choose the loader for a QSPI/OSPI/FMC flash on the board"));
    m_loaderClear = ui::button("close", {}, tr("Do not use an external memory"));
    extRow->addWidget(choose);
    extRow->addWidget(m_loaderName, 1);
    extRow->addWidget(m_loaderClear);
    grid->addLayout(extRow, 3, 2);
    grid->setColumnStretch(2, 1);
    root->addWidget(card);

    // ------------------------------------------------------------------ action
    auto *go = new QHBoxLayout;
    m_program = ui::button("auto", tr("  Program && Verify"), tr("F5. Connects by itself when necessary."), "primary");
    m_program->setMinimumHeight(46);
    m_program->setMinimumWidth(220);
    m_result = new QLabel;
    m_result->setWordWrap(true);
    m_result->setTextFormat(Qt::PlainText);
    go->addWidget(m_program);
    go->addSpacing(12);
    go->addWidget(m_result, 1);
    root->addLayout(go);

    auto *mapHead = ui::section(tr("Flash sectors"));
    root->addWidget(mapHead);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    m_map = new SectorMap;
    scroll->setWidget(m_map);
    root->addWidget(scroll, 1);

    // ------------------------------------------------------------------ behaviour
    connect(add, &QPushButton::clicked, this, &ProgramPage::addFilesRequested);
    connect(choose, &QPushButton::clicked, this, &ProgramPage::externalLoaderRequested);
    connect(m_loaderClear, &QPushButton::clicked, this, [this] { setExternalLoader({}); });
    connect(m_removeFile, &QPushButton::clicked, this, &ProgramPage::removeSelected);
    connect(m_program, &QPushButton::clicked, this, &ProgramPage::programRequested);
    connect(m_verify, &QCheckBox::toggled, m_readback, &QCheckBox::setEnabled);
    connect(m_eraseChip, &QCheckBox::toggled, this, [this](bool on) { m_skipSame->setEnabled(!on); m_keepRest->setEnabled(!on); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] { m_removeFile->setEnabled(!m_table->selectedItems().isEmpty()); });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (m_updating || it->row() >= m_files.size()) return;
        FirmwareFile &f = m_files[it->row()];
        if (it->column() == 0) f.enabled = it->checkState() == Qt::Checked;
        if (it->column() == 1) {
            uint32_t a;
            if (ui::parse(it->text(), &a)) { f.address = a; f.load(); }
        }
        // Not from inside the signal of the item that is replaced.
        QTimer::singleShot(0, this, [this] { rebuildTable(); });
    });
    m_watcher = new QFileSystemWatcher(this);
    m_changed = new QTimer(this);
    m_changed->setSingleShot(true);
    m_changed->setInterval(600); // the linker writes a file in several steps
    connect(m_watcher, &QFileSystemWatcher::fileChanged, m_changed, qOverload<>(&QTimer::start));
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, m_changed, qOverload<>(&QTimer::start));
    connect(m_changed, &QTimer::timeout, this, [this] {
        bool changed = false;
        for (FirmwareFile &f : m_files) {
            if (!f.changedOnDisk()) continue;
            f.load();
            changed = true;
            emit message(int(f.error.isEmpty() ? LogLevel::Info : LogLevel::Warning),
                         f.error.isEmpty() ? tr("%1 was changed and read again").arg(QFileInfo(f.path).fileName()) : tr("%1: %2").arg(QFileInfo(f.path).fileName(), f.error));
        }
        watch();
        if (!changed) return;
        rebuildTable();
        if (m_auto->isChecked() && std::none_of(m_files.begin(), m_files.end(), [](const FirmwareFile &f) { return f.enabled && !f.error.isEmpty(); })) emit programRequested();
    });
    connect(m_engine, &Engine::infoChanged, this, &ProgramPage::refreshPlan);
    connect(m_engine, &Engine::stateChanged, this, &ProgramPage::refreshPlan);
    connect(m_engine, &Engine::sectorState, this, [this](quint32 a, quint32 s, int st) { m_map->setState(a, s, SectorState(st)); });
    setExternalLoader({});
    rebuildTable();
}

void ProgramPage::addFile(const QString &path) {
    const QString p = QFileInfo(path).absoluteFilePath();
    auto it = std::find_if(m_files.begin(), m_files.end(), [&](const FirmwareFile &f) { return f.path.compare(p, Qt::CaseInsensitive) == 0; });
    if (it == m_files.end()) { FirmwareFile f; f.path = p; m_files.push_back(f); it = m_files.end() - 1; }
    it->enabled = true;
    it->load();
    if (!it->error.isEmpty()) emit message(int(LogLevel::Error), tr("%1: %2").arg(QFileInfo(p).fileName(), it->error));
    else emit message(int(LogLevel::Info), tr("%1: %2, %3 from %4").arg(QFileInfo(p).fileName(), HexFile::formatName(it->format), ui::size(it->bytes()), ui::hex(it->image[0].addr)));
    rebuildTable();
    watch();
    emit filesChanged();
}

void ProgramPage::removeSelected() {
    QVector<int> rows;
    for (const QModelIndex &i : m_table->selectionModel()->selectedRows()) rows << i.row();
    std::sort(rows.rbegin(), rows.rend());
    for (int r : std::as_const(rows)) m_files.remove(r);
    rebuildTable();
    watch();
    emit filesChanged();
}

void ProgramPage::watch() {
    if (!m_watcher->files().isEmpty()) m_watcher->removePaths(m_watcher->files());
    if (!m_watcher->directories().isEmpty()) m_watcher->removePaths(m_watcher->directories());
    // The folder too: many tools delete and create the file.
    for (const FirmwareFile &f : std::as_const(m_files)) {
        if (QFileInfo::exists(f.path)) m_watcher->addPath(f.path);
        if (QFileInfo(f.path).absoluteDir().exists()) m_watcher->addPath(QFileInfo(f.path).absolutePath());
    }
}

void ProgramPage::rebuildTable() {
    m_updating = true;
    const auto &c = Theme::colors();
    m_table->setRowCount(int(m_files.size()));
    for (int r = 0; r < m_files.size(); ++r) {
        const FirmwareFile &f = m_files[r];
        const QFileInfo fi(f.path);
        auto cell = [&](int col, const QString &text, bool edit = false) {
            auto *it = new QTableWidgetItem(text);
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | (edit ? Qt::ItemIsEditable : Qt::NoItemFlags));
            if (!f.enabled) it->setForeground(c.textFaint);
            m_table->setItem(r, col, it);
            return it;
        };
        auto *name = cell(0, fi.fileName());
        name->setFlags(name->flags() | Qt::ItemIsUserCheckable);
        name->setCheckState(f.enabled ? Qt::Checked : Qt::Unchecked);
        const bool bin = f.format == ImageFormat::Binary;
        auto *addr = cell(1, bin ? ui::hex(f.address) : f.image.isEmpty() ? QString() : ui::hex(f.image[0].addr), bin);
        addr->setFont(Theme::monoFont(9));
        addr->setToolTip(bin ? tr("Double-click to change where the binary file goes") : tr("From the file"));
        cell(2, f.error.isEmpty() ? ui::size(f.bytes()) : tr("error"));
        cell(3, f.error.isEmpty() ? HexFile::formatName(f.format) : f.error)->setToolTip(f.error);
        cell(4, fi.absolutePath())->setToolTip(f.path);
        if (!f.error.isEmpty()) for (int k = 2; k < 4; ++k) m_table->item(r, k)->setForeground(c.danger);
    }
    m_updating = false;
    m_table->setVisible(!m_files.isEmpty());
    m_empty->setVisible(m_files.isEmpty());
    m_removeFile->setVisible(!m_files.isEmpty());
    m_removeFile->setEnabled(!m_table->selectedItems().isEmpty());
    refreshPlan();
}

void ProgramPage::refreshPlan() {
    Image all;
    for (const FirmwareFile &f : std::as_const(m_files)) if (f.enabled) all += f.image;
    const Region *show = nullptr;
    if (m_engine->isConnected())
        for (const Region &r : m_engine->regions()) if (r.kind == RegionKind::Flash && !r.sectors.isEmpty()) { show = &r; break; }
    m_map->setRegion(show);
    m_map->setPlanned(all);
    setBusy(m_engine->busy());
}

ProgramJob ProgramPage::job() {
    bool reread = false;
    for (FirmwareFile &f : m_files) if (f.changedOnDisk() || !f.error.isEmpty()) { f.load(); reread = true; }
    if (reread) rebuildTable();
    ProgramJob j;
    j.addFiles(m_files);
    j.options.eraseChip = m_eraseChip->isChecked();
    j.options.skipSame = m_skipSame->isChecked() && !j.options.eraseChip;
    j.options.verify = m_verify->isChecked();
    j.options.fullReadback = m_readback->isChecked();
    j.options.keepRest = m_keepRest->isChecked() && !j.options.eraseChip;
    j.optionBytes = ProgramJob::parseOptions(m_options->text());
    j.removeProtection = m_unprotect->isChecked();
    j.run = m_run->isChecked();
    return j;
}

void ProgramPage::setOptionBytes(const QString &text) { m_options->setText(text); }

void ProgramPage::showResult(bool ok, const QString &text) {
    const auto &c = Theme::colors();
    m_result->setStyleSheet(text.isEmpty() ? QString() : QStringLiteral("color:%1; font-size:11pt; font-weight:600;").arg((ok ? c.success : c.danger).name()));
    m_result->setText(text);
}

void ProgramPage::setBusy(bool busy) {
    m_program->setEnabled(!busy && std::any_of(m_files.begin(), m_files.end(), [](const FirmwareFile &f) { return f.enabled; }));
    if (busy) m_map->resetStates();
}

void ProgramPage::setExternalLoader(const QString &path) {
    const bool changed = path != m_loader;
    m_loader = path;
    m_loaderName->setText(path.isEmpty() ? tr("none") : QFileInfo(path).completeBaseName());
    m_loaderClear->setVisible(!path.isEmpty());
    if (changed) emit externalLoaderChanged(path);
}

void ProgramPage::loadSettings() {
    QSettings s;
    s.beginGroup("stm32/program");
    m_eraseChip->setChecked(s.value("eraseChip", false).toBool());
    m_skipSame->setChecked(s.value("skipSame", true).toBool());
    m_verify->setChecked(s.value("verify", true).toBool());
    m_keepRest->setChecked(s.value("keepRest", false).toBool());
    m_readback->setChecked(s.value("readback", false).toBool());
    m_run->setChecked(s.value("run", true).toBool());
    m_auto->setChecked(s.value("auto", false).toBool());
    m_unprotect->setChecked(s.value("unprotect", false).toBool());
    if (const QString l = s.value("loader").toString(); QFileInfo::exists(l)) setExternalLoader(l);
    const int n = s.beginReadArray("files");
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        FirmwareFile f;
        f.path = s.value("path").toString();
        if (!QFileInfo::exists(f.path)) continue;
        f.address = s.value("address", 0x08000000u).toUInt();
        f.enabled = s.value("enabled", true).toBool();
        f.load();
        m_files.push_back(f);
    }
    s.endArray();
    rebuildTable();
    watch();
}

void ProgramPage::saveSettings() const {
    QSettings s;
    s.beginGroup("stm32/program");
    s.setValue("eraseChip", m_eraseChip->isChecked());
    s.setValue("skipSame", m_skipSame->isChecked());
    s.setValue("verify", m_verify->isChecked());
    s.setValue("keepRest", m_keepRest->isChecked());
    s.setValue("readback", m_readback->isChecked());
    s.setValue("run", m_run->isChecked());
    s.setValue("auto", m_auto->isChecked());
    s.setValue("unprotect", m_unprotect->isChecked());
    s.setValue("loader", m_loader);
    s.remove("files");
    s.beginWriteArray("files", int(m_files.size()));
    for (int i = 0; i < m_files.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue("path", m_files[i].path);
        s.setValue("address", m_files[i].address);
        s.setValue("enabled", m_files[i].enabled);
    }
    s.endArray();
}

} // namespace ast
