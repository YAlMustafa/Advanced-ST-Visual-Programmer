#include "ProgramPage.h"
#include "SectorMap.h"
#include "ui/Ui.h"
#include "ui/Widgets.h"
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QScrollArea>
#include <QJsonArray>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace ast {

using namespace stm32;

ProgramPage::ProgramPage(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(1, 1, 1, 1);
    auto *page = new QScrollArea; // small windows
    page->setWidgetResizable(true);
    page->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget;
    page->setWidget(content);
    outer->addWidget(page);
    auto *root = new QVBoxLayout(content);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    // ------------------------------------------------------------------ files
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr("Firmware"));
    title->setObjectName("h1");
    m_addFile = ui::button("add", tr("Add…"), tr("Add another file: HEX, S19, BIN, ELF/AXF (Ctrl+O). Files can also be dropped on the window."));
    m_removeFile = ui::button("clear", tr("Remove"), tr("Take the selected files off the list"));
    head->addWidget(title);
    head->addStretch();
    head->addWidget(m_removeFile);
    head->addWidget(m_addFile);
    root->addLayout(head);

    m_table = new QTableWidget(0, 5);
    m_table->setHorizontalHeaderLabels({tr("File"), tr("Address"), tr("Size"), tr("Format"), tr("Folder")});
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(34);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setTextElideMode(Qt::ElideMiddle);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(0, 280);
    m_table->setColumnWidth(1, 120);
    m_table->setColumnWidth(2, 100);
    m_table->setColumnWidth(3, 130);
    root->addWidget(m_table);
    m_empty = new EmptyState("drop", tr("Drop your firmware here"), tr("HEX, S19, BIN or ELF. Several files at once are fine, for example a bootloader and an application."), tr("Choose files…"));
    m_empty->setDropZone(true);
    m_empty->setMinimumHeight(220);
    root->addWidget(m_empty);

    // ------------------------------------------------------------------ options
    auto *card = ui::card();
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(14, 12, 14, 10);
    cl->setSpacing(8);
    cl->addWidget(ui::section(tr("When programming")));
    auto *usual = new QGridLayout;
    auto *rare = new QGridLayout;
    auto check = [&](QGridLayout *grid, const QString &text, const QString &tip, bool on, int row, int col) {
        auto *b = new QCheckBox(text);
        b->setToolTip(tip);
        b->setChecked(on);
        grid->addWidget(b, row, col);
        return b;
    };
    for (auto *g : {usual, rare}) {
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(28);
        g->setVerticalSpacing(4);
        g->setColumnStretch(2, 1);
        g->setColumnMinimumWidth(0, 270);
    }
    m_skipSame = check(usual, tr("Write only what changed"), tr("Sectors that already hold the right data are neither erased nor written. Much faster and saves flash wear."), true, 0, 0);
    m_verify = check(usual, tr("Verify"), tr("Compares the flash with the file after programming"), true, 1, 0);
    m_run = check(usual, tr("Start the firmware when done"), tr("Resets the device after programming"), true, 0, 1);
    m_auto = check(usual, tr("Program again when a file changes"), tr("For development: every new build is written as soon as the compiler is finished"), false, 1, 1);
    cl->addLayout(usual);
    m_more = new Disclosure(tr("More options"));
    m_eraseChip = check(rare, tr("Erase the whole chip first"), tr("Also removes data outside the file. Slower than writing only what changed."), false, 0, 0);
    m_keepRest = check(rare, tr("Keep other data in shared sectors"), tr("When a file covers a sector only partly, the rest of that sector is read first and written back."), false, 1, 0);
    m_readback = check(rare, tr("Verify byte by byte"), tr("Reads everything back instead of comparing checksums calculated by the device"), false, 0, 1);
    m_unprotect = check(rare, tr("Remove read-out protection if set"), tr("The device erases its whole flash when level 1 is removed"), false, 1, 1);
    m_more->body()->addLayout(rare);
    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setHorizontalSpacing(14);
    m_options = new QLineEdit;
    m_options->setPlaceholderText(tr("none, or for example RDP=0xBB, BOR_LEV=2"));
    m_options->setClearButtonEnabled(true);
    m_options->setMaximumWidth(430);
    m_options->setToolTip(tr("Written after the firmware, if the device has other values. Easier: change them on the option bytes page and press \"Use when programming\"."));
    form->addRow(tr("Option bytes"), m_options);
    auto *extRow = new QHBoxLayout;
    m_loaderName = new QLabel;
    m_loaderName->setObjectName("muted");
    auto *choose = ui::button("memory", tr("Choose…"), tr("Choose the loader for a QSPI/OSPI/FMC flash on the board"));
    m_loaderClear = ui::button("close", {}, tr("Do not use an external memory"));
    extRow->addWidget(m_loaderName);
    extRow->addWidget(choose);
    extRow->addWidget(m_loaderClear);
    extRow->addStretch();
    form->addRow(tr("External memory"), extRow);
    m_more->body()->addLayout(form);
    cl->addWidget(m_more);
    root->addWidget(card);

    // ------------------------------------------------------------------ sectors
    m_mapBox = new QWidget;
    m_mapBox->setMinimumHeight(110);
    auto *ml = new QVBoxLayout(m_mapBox);
    ml->setContentsMargins(0, 6, 0, 0);
    ml->addWidget(ui::section(tr("Flash of the device")));
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    m_map = new SectorMap;
    scroll->setWidget(m_map);
    ml->addWidget(scroll, 1);
    root->addWidget(m_mapBox, 1);
    root->addStretch();

    // ------------------------------------------------------------------ behaviour
    connect(m_addFile, &QPushButton::clicked, this, &ProgramPage::addFilesRequested);
    connect(m_empty, &EmptyState::clicked, this, &ProgramPage::addFilesRequested);
    connect(choose, &QPushButton::clicked, this, &ProgramPage::externalLoaderRequested);
    connect(m_loaderClear, &QPushButton::clicked, this, [this] { setExternalLoader({}); });
    connect(m_removeFile, &QPushButton::clicked, this, &ProgramPage::removeSelected);
    for (auto *b : {m_eraseChip, m_keepRest, m_readback, m_unprotect}) connect(b, &QCheckBox::toggled, this, &ProgramPage::updateSummary);
    connect(m_options, &QLineEdit::textChanged, this, [this] { updateSummary(); emit filesChanged(); });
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
        QTimer::singleShot(0, this, [this] { rebuildTable(); emit filesChanged(); });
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
        emit filesChanged();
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
        cell(4, QDir::toNativeSeparators(fi.absolutePath()))->setToolTip(f.path);
        if (!f.error.isEmpty()) for (int k = 2; k < 4; ++k) m_table->item(r, k)->setForeground(c.danger);
    }
    m_updating = false;
    m_table->setVisible(!m_files.isEmpty());
    m_empty->setVisible(m_files.isEmpty());
    // As high as its rows: what comes next is not pushed out of sight.
    const int rows = std::clamp(int(m_files.size()), 1, 6);
    m_table->setFixedHeight(m_table->horizontalHeader()->sizeHint().height() + rows * 34 + 14);
    m_removeFile->setVisible(!m_files.isEmpty());
    m_addFile->setVisible(!m_files.isEmpty());
    m_removeFile->setEnabled(!m_table->selectedItems().isEmpty());
    refreshPlan();
}

void ProgramPage::refreshPlan() {
    Image all;
    for (const FirmwareFile &f : std::as_const(m_files)) if (f.enabled) all += f.image;
    const Region *show = nullptr;
    if (m_engine->isConnected())
        for (const Region &r : m_engine->regions()) if (r.kind == RegionKind::Flash && !r.sectors.isEmpty()) { show = &r; break; }
    m_mapBox->setVisible(show);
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

QString ProgramPage::summary() const {
    QStringList names;
    for (const FirmwareFile &f : m_files) if (f.enabled) names << QFileInfo(f.path).fileName();
    if (names.isEmpty()) return m_options->text().trimmed().isEmpty() ? QString() : tr("Option bytes only");
    return names.size() == 1 ? names.first() : tr("%1 files").arg(names.size());
}

void ProgramPage::setOptionBytes(const QString &text) { m_options->setText(text); }

void ProgramPage::setDropHighlight(bool on) { m_empty->setDropZone(true, on); }

void ProgramPage::refreshTheme() {
    m_empty->refreshTheme();
    m_more->refreshTheme();
    rebuildTable();
}

void ProgramPage::setBusy(bool busy) {
    if (busy) m_map->resetStates();
}

void ProgramPage::updateSummary() {
    // Hidden settings must never be a surprise.
    QStringList on;
    if (m_eraseChip->isChecked()) on << tr("erases the whole chip");
    if (m_keepRest->isChecked()) on << tr("keeps other data");
    if (m_readback->isChecked()) on << tr("verifies byte by byte");
    if (m_unprotect->isChecked()) on << tr("removes protection");
    if (const QString o = m_options->text().trimmed(); !o.isEmpty()) on << tr("option bytes %1").arg(o);
    if (!m_loader.isEmpty()) on << tr("external memory %1").arg(QFileInfo(m_loader).completeBaseName());
    m_more->setSummary(on.isEmpty() ? QString() : tr("In use: %1").arg(on.join(", ")), !on.isEmpty());
}

void ProgramPage::setExternalLoader(const QString &path) {
    const bool changed = path != m_loader;
    m_loader = path;
    m_loaderName->setText(path.isEmpty() ? tr("none") : QFileInfo(path).completeBaseName());
    m_loaderClear->setVisible(!path.isEmpty());
    updateSummary();
    if (changed) emit externalLoaderChanged(path);
}

QVector<ProgramPage::Setting> ProgramPage::settings() const {
    return {{"eraseChip", m_eraseChip, false}, {"skipSame", m_skipSame, true}, {"verify", m_verify, true}, {"keepRest", m_keepRest, false},
            {"readback", m_readback, false}, {"run", m_run, true}, {"auto", m_auto, false}, {"unprotect", m_unprotect, false}};
}

QJsonObject ProgramPage::toJson() const {
    QJsonObject options;
    for (const Setting &x : settings()) options[x.key] = x.box->isChecked();
    QJsonArray files;
    for (const FirmwareFile &f : m_files) files.append(QJsonObject{{"path", f.path}, {"address", qint64(f.address)}, {"enabled", f.enabled}});
    return {{"files", files}, {"options", options}, {"optionBytes", m_options->text().trimmed()}, {"externalLoader", m_loader}};
}

void ProgramPage::fromJson(const QJsonObject &o) {
    const QJsonObject options = o["options"].toObject();
    for (const Setting &x : settings()) x.box->setChecked(options[x.key].toBool(x.usual));
    m_options->setText(o["optionBytes"].toString());
    const QString loader = o["externalLoader"].toString();
    if (!loader.isEmpty() && !QFileInfo::exists(loader)) emit message(int(LogLevel::Error), tr("The external loader %1 was not found").arg(QDir::toNativeSeparators(loader)));
    setExternalLoader(QFileInfo::exists(loader) ? loader : QString());
    m_files.clear();
    for (const QJsonValue &v : o["files"].toArray()) {
        FirmwareFile f;
        f.path = v["path"].toString();
        f.address = uint32_t(v["address"].toInteger(0x08000000));
        f.enabled = v["enabled"].toBool(true);
        f.load();
        // A missing file stays in the list, marked as an error: nothing is programmed without it.
        if (!f.error.isEmpty()) emit message(int(LogLevel::Error), tr("%1: %2").arg(QDir::toNativeSeparators(f.path), f.error));
        m_files.push_back(f);
    }
    rebuildTable();
    watch();
    emit filesChanged();
}

void ProgramPage::loadSettings() {
    QSettings s;
    s.beginGroup("stm32/program");
    for (const Setting &x : settings()) x.box->setChecked(s.value(x.key, x.usual).toBool());
    m_more->setOpen(s.value("moreOpen", false).toBool());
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
    for (const Setting &x : settings()) s.setValue(x.key, x.box->isChecked());
    s.setValue("loader", m_loader);
    s.setValue("moreOpen", m_more->isOpen());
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
