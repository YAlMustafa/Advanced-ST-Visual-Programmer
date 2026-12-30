#include "ConnectPanel.h"
#include "ui/Ui.h"
#include "ui/Widgets.h"
#include <QComboBox>
#include <QCompleter>
#include <QFormLayout>
#include <QLineEdit>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>

namespace ast {

using namespace stm32;
using ui::section;

static QWidget *formBox(QFormLayout **form) {
    auto *w = new QWidget;
    *form = new QFormLayout(w);
    (*form)->setContentsMargins(0, 0, 0, 0);
    (*form)->setSpacing(6);
    (*form)->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return w;
}

static QComboBox *combo(std::initializer_list<std::pair<QString, int>> items, const QString &tip) {
    auto *c = new QComboBox;
    for (const auto &i : items) c->addItem(i.first, i.second);
    c->setToolTip(tip);
    return c;
}

static void selectData(QComboBox *c, int v) { if (const int i = c->findData(v); i >= 0) c->setCurrentIndex(i); }

ConnectPanel::ConnectPanel(Engine *engine, QWidget *parent) : QWidget(parent), m_engine(engine) {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget;
    auto *root = new QVBoxLayout(body);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(8);
    scroll->setWidget(body);
    outer->addWidget(scroll);

    root->addWidget(section(tr("Connection")));
    auto *row = new QHBoxLayout;
    m_conn = new QComboBox;
    m_conn->setMinimumHeight(32);
    m_conn->setPlaceholderText(tr("Plug in an ST-LINK or choose…"));
    m_conn->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_refresh = ui::button("refresh", {}, tr("Search again (happens by itself when something is plugged in)"));
    row->addWidget(m_conn, 1);
    row->addWidget(m_refresh);
    root->addLayout(row);
    m_kindHint = ui::muted();
    root->addWidget(m_kindHint);
    m_trySim = ui::button("chip", tr("  No board? Try the simulator"), tr("A virtual STM32 to get to know the program. Nothing real is programmed."), "plain");
    root->addWidget(m_trySim);
    m_settings = new Disclosure(tr("Settings"));

    QFormLayout *f;
    m_debugBox = formBox(&f);
    m_port = combo({{tr("SWD"), int(DebugPort::Swd)}, {tr("JTAG"), int(DebugPort::Jtag)}}, tr("SWD needs only SWDIO, SWCLK and GND"));
    m_speed = combo({{"24 MHz", 24000}, {"15 MHz", 15000}, {"8 MHz", 8000}, {"4 MHz", 4000}, {"1.8 MHz", 1800}, {"950 kHz", 950}, {"480 kHz", 480}, {"240 kHz", 240}, {"100 kHz", 100}},
                    tr("Highest clock to use. The probe picks the nearest one it supports; if the connection fails, slower ones are tried by themselves."));
    m_mode = combo({{tr("Normal"), int(ConnectMode::Normal)}, {tr("Under reset"), int(ConnectMode::UnderReset)}, {tr("Hot plug (do not stop)"), int(ConnectMode::HotPlug)}},
                   tr("Normal: tries the other ways and lower speeds by itself when the device does not answer.\n"
                      "Under reset: for firmware that switches the debug pins off or sleeps. Needs the NRST wire.\n"
                      "Hot plug: look at a running device without stopping or resetting it."));
    m_reset = combo({{tr("Software"), int(ResetMode::Software)}, {tr("Hardware (NRST)"), int(ResetMode::Hardware)}}, tr("How the device is reset"));
    m_ap = combo({{tr("Automatic"), -1}, {"0", 0}, {"1", 1}, {"2", 2}, {"3", 3}}, tr("Access port of the core, only relevant for multi-core devices"));
    f->addRow(tr("Port"), m_port);
    f->addRow(tr("Speed"), m_speed);
    f->addRow(tr("Mode"), m_mode);
    f->addRow(tr("Reset"), m_reset);
    f->addRow(tr("Access port"), m_ap);
    m_settings->body()->addWidget(m_debugBox);

    m_uartBox = formBox(&f);
    m_baud = combo({{"9600", 9600}, {"19200", 19200}, {"38400", 38400}, {"57600", 57600}, {"115200", 115200}, {"230400", 230400}, {"460800", 460800}, {"921600", 921600}}, tr("The bootloader adapts to the chosen speed. Older devices only work up to 115200."));
    selectData(m_baud, 115200);
    m_lines = combo({{tr("By hand (BOOT0, reset)"), int(BootLines::None)}, {tr("DTR = reset, RTS = BOOT0"), int(BootLines::DtrResetRtsBoot)}, {tr("RTS = reset, DTR = BOOT0"), int(BootLines::RtsResetDtrBoot)}},
                    tr("Some USB-UART adapters can start the bootloader by themselves"));
    f->addRow(tr("Baud rate"), m_baud);
    f->addRow(tr("Bootloader"), m_lines);
    m_settings->body()->addWidget(m_uartBox);

    m_hintBox = formBox(&f);
    m_hint = new QComboBox;
    m_hint->addItem(tr("Find out by itself"), 0);
    m_hint->setToolTip(tr("Some USB bootloaders do not tell which device it is. Choose it here to work with option bytes."));
    m_hint->setMaxVisibleItems(20);
    f->addRow(tr("Device"), m_hint);
    root->addWidget(m_hintBox);

    m_bridgeBox = formBox(&f);
    m_bridge = new QLineEdit;
    m_bridge->setPlaceholderText("add=0x56 br=400");
    m_bridge->setToolTip(tr("Extra connection settings, as described for STM32_Programmer_CLI.\nI2C: add=0x56 br=400   SPI: br=375 cpha=0 cpol=0   CAN: br=125 fmi=0"));
    f->addRow(tr("Settings"), m_bridge);
    m_settings->body()->addWidget(m_bridgeBox);

    m_simBox = formBox(&f);
    m_sim = combo({{"STM32F407 (1 MB)", 0x413}, {"STM32F103 (128 KB)", 0x410}, {"STM32G431 (128 KB)", 0x468}}, tr("The simulator runs ST's real flash algorithms on a virtual device"));
    f->addRow(tr("Device"), m_sim);
    root->addWidget(m_simBox);

    root->addWidget(m_settings);
    // Not the main button: programming connects by itself.
    m_connect = ui::button("connect", tr("  Connect"), tr("Only needed to look at the device. Programming connects by itself. (F9)"), "plain");
    m_connect->setMinimumHeight(34);
    m_state = new QLabel;
    m_state->setObjectName("chip");
    m_state->setWordWrap(true);
    root->addWidget(m_state);
    root->addWidget(m_connect);

    root->addSpacing(8);
    root->addWidget(section(tr("Device")));
    m_card = ui::card();
    auto *cl = new QVBoxLayout(m_card);
    cl->setContentsMargins(12, 10, 12, 12);
    cl->setSpacing(6);
    m_name = new QLabel;
    m_name->setObjectName("h1");
    m_name->setWordWrap(true);
    m_prot = new QLabel;
    m_prot->setMinimumHeight(22);
    m_details = new QLabel;
    m_details->setTextFormat(Qt::RichText);
    m_details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_details->setWordWrap(true);
    m_unprotect = ui::button("unlock", tr("Remove protection…"), tr("Sets the read-out protection back to level 0. The device erases its whole flash."), "danger");
    cl->addWidget(m_name);
    cl->addWidget(m_prot, 0, Qt::AlignLeft);
    cl->addWidget(m_details);
    cl->addWidget(m_unprotect);
    root->addWidget(m_card);
    root->addStretch();

    connect(m_conn, qOverload<int>(&QComboBox::activated), this, [this](int) {
        if (const auto *c = current()) m_wanted = c->id;
        m_error.clear();
        kindChanged();
    });
    connect(m_refresh, &QPushButton::clicked, this, &ConnectPanel::rescanRequested);
    connect(m_connect, &QPushButton::clicked, this, [this] { m_engine->isConnected() ? emit disconnectRequested() : emit connectRequested(); });
    connect(m_trySim, &QPushButton::clicked, this, [this] { select("sim"); });
    for (auto *c : {m_port, m_speed, m_mode, m_reset, m_ap, m_baud, m_lines}) connect(c, qOverload<int>(&QComboBox::currentIndexChanged), this, &ConnectPanel::updateSummary);
    connect(m_bridge, &QLineEdit::textChanged, this, &ConnectPanel::updateSummary);
    connect(m_unprotect, &QPushButton::clicked, this, &ConnectPanel::unprotectRequested);
    connect(m_engine, &Engine::stateChanged, this, [this] { if (m_engine->state() != Engine::State::Disconnected) m_error.clear(); refreshState(); });
    connect(m_engine, &Engine::infoChanged, this, &ConnectPanel::refreshState);
    connect(m_engine, &Engine::started, this, &ConnectPanel::refreshState);
    connect(m_engine, &Engine::finished, this, &ConnectPanel::refreshState);
    kindChanged();
}

const ConnectionInfo *ConnectPanel::current() const {
    const int i = m_conn->currentIndex();
    return i >= 0 && i < m_list.size() ? &m_list[i] : nullptr;
}

void ConnectPanel::setConnections(const QVector<ConnectionInfo> &list) {
    m_list = list;
    m_conn->clear();
    const auto &c = Theme::colors();
    static const QHash<int, QString> icons{{ConnectionInfo::StLink, "usb"}, {ConnectionInfo::JLink, "usb"}, {ConnectionInfo::Dfu, "usb"},
                                           {ConnectionInfo::Uart, "plug"}, {ConnectionInfo::Bridge, "plug"}, {ConnectionInfo::Simulator, "chip"}};
    for (const ConnectionInfo &i : m_list) {
        m_conn->addItem(Icons::get(icons.value(i.kind), c.textMuted), i.name);
        m_conn->setItemData(m_conn->count() - 1, i.detail, Qt::ToolTipRole);
    }
    int sel = -1;
    for (int i = 0; i < m_list.size(); ++i) if (m_list[i].id == m_wanted) sel = i;
    // Without the remembered one take real hardware, but never the simulator by itself.
    for (int i = 0; i < m_list.size() && sel < 0; ++i)
        if (m_list[i].kind == ConnectionInfo::StLink || m_list[i].kind == ConnectionInfo::JLink || m_list[i].kind == ConnectionInfo::Dfu) sel = i;
    m_conn->setCurrentIndex(sel);
    kindChanged();
    refreshState();
}

void ConnectPanel::setDevices(const QVector<DeviceInfo> &devices) {
    const int keep = m_wantedHint ? m_wantedHint : m_hint->currentData().toInt();
    while (m_hint->count() > 1) m_hint->removeItem(1);
    for (const DeviceInfo &d : devices) m_hint->addItem(QStringLiteral("%1  (0x%2)").arg(d.name).arg(d.id, 3, 16, QChar('0')), d.id);
    selectData(m_hint, keep);
}

bool ConnectPanel::select(const QString &key) {
    const ConnectionInfo *c = Connections::find(m_list, key);
    if (!c) return false;
    m_wanted = c->id;
    m_conn->setCurrentIndex(int(c - m_list.constData()));
    kindChanged();
    return true;
}

void ConnectPanel::setSimulatedDevice(int id) { selectData(m_sim, id); }

ConnectSettings ConnectPanel::settings() const {
    ConnectSettings s;
    s.debug.port = DebugPort(m_port->currentData().toInt());
    s.debug.freqKHz = m_speed->currentData().toInt();
    s.debug.mode = ConnectMode(m_mode->currentData().toInt());
    s.debug.reset = ResetMode(m_reset->currentData().toInt());
    s.debug.ap = m_ap->currentData().toInt();
    s.baud = m_baud->currentData().toInt();
    s.lines = BootLines(m_lines->currentData().toInt());
    s.deviceHint = m_hint->currentData().toInt();
    s.bridgeParams = m_bridge->text().trimmed();
    s.simDevice = m_sim->currentData().toInt();
    return s;
}

QJsonObject ConnectPanel::toJson() const {
    return {{"port", m_port->currentData().toInt()}, {"speed", m_speed->currentData().toInt()}, {"mode", m_mode->currentData().toInt()},
            {"reset", m_reset->currentData().toInt()}, {"ap", m_ap->currentData().toInt()}, {"baud", m_baud->currentData().toInt()},
            {"lines", m_lines->currentData().toInt()}, {"hint", m_hint->currentData().toInt()}, {"bridge", m_bridge->text()}};
}

void ConnectPanel::fromJson(const QJsonObject &o) {
    selectData(m_port, o["port"].toInt(0));
    selectData(m_speed, o["speed"].toInt(4000));
    selectData(m_mode, o["mode"].toInt(0));
    selectData(m_reset, o["reset"].toInt(0));
    selectData(m_ap, o["ap"].toInt(-1));
    selectData(m_baud, o["baud"].toInt(115200));
    selectData(m_lines, o["lines"].toInt(0));
    m_wantedHint = o["hint"].toInt(0); // the list of devices may still be loading
    selectData(m_hint, m_wantedHint);
    m_bridge->setText(o["bridge"].toString());
    updateSummary();
}

void ConnectPanel::loadSettings() {
    QSettings s;
    s.beginGroup("stm32/connection");
    m_wanted = s.value("id").toString();
    selectData(m_port, s.value("port", 0).toInt());
    selectData(m_speed, s.value("speed", 4000).toInt());
    selectData(m_mode, s.value("mode", 0).toInt());
    selectData(m_reset, s.value("reset", 0).toInt());
    selectData(m_ap, s.value("ap", -1).toInt());
    selectData(m_baud, s.value("baud", 115200).toInt());
    selectData(m_lines, s.value("lines", 0).toInt());
    m_wantedHint = s.value("hint", 0).toInt();
    m_bridge->setText(s.value("bridge").toString());
    selectData(m_sim, s.value("sim", 0x413).toInt());
    m_settings->setOpen(s.value("settingsOpen", false).toBool());
}

void ConnectPanel::saveSettings() const {
    QSettings s;
    s.beginGroup("stm32/connection");
    s.setValue("id", m_wanted);
    s.setValue("port", m_port->currentData());
    s.setValue("speed", m_speed->currentData());
    s.setValue("mode", m_mode->currentData());
    s.setValue("reset", m_reset->currentData());
    s.setValue("ap", m_ap->currentData());
    s.setValue("baud", m_baud->currentData());
    s.setValue("lines", m_lines->currentData());
    s.setValue("hint", m_hint->currentData());
    s.setValue("bridge", m_bridge->text());
    s.setValue("sim", m_sim->currentData());
    s.setValue("settingsOpen", m_settings->isOpen());
}

void ConnectPanel::kindChanged() {
    const ConnectionInfo *c = current();
    const int k = c ? int(c->kind) : -1;
    m_debugBox->setVisible(k == ConnectionInfo::StLink || k == ConnectionInfo::JLink);
    m_uartBox->setVisible(k == ConnectionInfo::Uart);
    m_bridgeBox->setVisible(k == ConnectionInfo::Bridge);
    updateSummary();
    QString hint;
    switch (k) {
    case -1: hint = tr("No probe found. ST-LINK, J-Link and USB bootloaders appear here as soon as they are plugged in."); break;
    case ConnectionInfo::Uart: hint = tr("Set BOOT0 high, reset the board, then connect. TX and RX are crossed."); break;
    case ConnectionInfo::Dfu: hint = tr("The device runs its USB bootloader."); break;
    case ConnectionInfo::Bridge: hint = tr("Uses the bridge connector of an STLINK-V3 through ST's command-line tool."); break;
    case ConnectionInfo::Simulator: hint = tr("Virtual device: nothing real is programmed."); break;
    default: break;
    }
    m_conn->setToolTip(c ? c->detail : QString()); // the USB address matters only with several probes
    m_kindHint->setText(hint);
    refreshState();
    emit selectionChanged();
}

void ConnectPanel::updateSummary() {
    const ConnectionInfo *c = current();
    QString s;
    bool unusual = false;
    if (c && (c->kind == ConnectionInfo::StLink || c->kind == ConnectionInfo::JLink)) {
        s = QStringLiteral("%1 · %2").arg(m_port->currentText(), m_speed->currentText());
        unusual = m_mode->currentData().toInt() != int(ConnectMode::Normal);
        if (unusual) s += " · " + m_mode->currentText();
    } else if (c && c->kind == ConnectionInfo::Uart) s = tr("%1 baud").arg(m_baud->currentText());
    else if (c && c->kind == ConnectionInfo::Bridge) s = m_bridge->text().trimmed();
    m_settings->setSummary(s, unusual);
}

void ConnectPanel::setError(const QString &text, bool connecting) {
    m_error = text;
    m_connectFailed = connecting;
    refreshState();
}

void ConnectPanel::refreshState() {
    const auto &c = Theme::colors();
    const bool on = m_engine->isConnected(), busy = m_engine->busy();
    const bool connecting = m_engine->state() == Engine::State::Connecting;
    for (QWidget *w : {(QWidget *)m_conn, m_debugBox, m_uartBox, m_hintBox, m_bridgeBox, m_simBox, (QWidget *)m_refresh}) w->setEnabled(!on && !busy);
    m_connect->setEnabled(!busy && (on || current()));
    m_connect->setText(on ? tr("  Disconnect") : connecting ? tr("  Connecting…") : m_connectFailed && !m_error.isEmpty() ? tr("  Try again") : tr("  Connect"));
    m_connect->setIcon(Icons::get(on ? "close" : "connect", c.textMuted));
    // While connected the settings cannot be changed: they make room for the device.
    const ConnectionInfo *cur = current();
    const int kind = cur ? int(cur->kind) : -1;
    const bool debug = kind == ConnectionInfo::StLink || kind == ConnectionInfo::JLink;
    m_kindHint->setVisible(!on && !m_kindHint->text().isEmpty());
    m_trySim->setVisible(!cur && !on);
    m_settings->setVisible(!on && (debug || kind == ConnectionInfo::Uart || kind == ConnectionInfo::Bridge));
    m_simBox->setVisible(!on && kind == ConnectionInfo::Simulator);
    m_hintBox->setVisible(!on && kind == ConnectionInfo::Dfu);
    m_connect->setVisible(cur || on);
    if (on) {
        m_state->setText(tr("Connected: %1").arg(m_engine->info().connection));
        ui::setStyleName(m_state, "chipOk");
    } else if (connecting) {
        m_state->setText(tr("Connecting…"));
        ui::setStyleName(m_state, "chip");
    } else if (!m_error.isEmpty()) {
        m_state->setText(m_error);
        ui::setStyleName(m_state, "chipDanger");
    } else {
        m_state->clear();
        ui::setStyleName(m_state, "chip");
    }
    m_state->setVisible(!m_state->text().isEmpty());
    refreshDevice();
}

void ConnectPanel::refreshDevice() {
    const TargetInfo &i = m_engine->info();
    const bool on = m_engine->isConnected();
    m_prot->setVisible(on);
    m_unprotect->setVisible(on && i.rdpLevel == 1);
    m_unprotect->setEnabled(!m_engine->busy());
    if (!on) {
        m_name->setText(tr("No device"));
        m_details->setText(QStringLiteral("<span style='color:%1'>%2</span>").arg(Theme::colors().textMuted.name(), tr("The type is detected when you connect.")));
        return;
    }
    m_name->setText(ui::deviceName(i.name));
    m_name->setToolTip(i.name);
    m_prot->clear(); // the label measures its text again with the style that is set first
    ui::setStyleName(m_prot, i.rdpLevel == 0 ? "chipOk" : i.rdpLevel == 1 ? "chipWarn" : "chipDanger");
    m_prot->setText(i.rdpLevel == 0 ? tr("Not protected") : tr("Read-out protected, level %1").arg(i.rdpLevel));
    QString t = "<table cellspacing=0 cellpadding=2>";
    auto line = [&](const QString &k, const QString &v) {
        if (!v.isEmpty()) t += QStringLiteral("<tr><td style='color:%1; padding-right:10px'>%2</td><td>%3</td></tr>").arg(Theme::colors().textMuted.name(), k, v);
    };
    if (i.deviceId) line(tr("ID"), QStringLiteral("0x%1%2").arg(i.deviceId, 3, 16, QChar('0')).arg(i.revision ? tr(", revision 0x%1").arg(i.revision, 0, 16) : QString()));
    line(tr("Core"), i.cpu);
    if (i.flashKb) line(tr("Flash"), ui::size(qint64(i.flashKb) * 1024));
    for (const Region &r : m_engine->regions()) if (r.kind == RegionKind::External) line(tr("External"), QStringLiteral("%1, %2").arg(r.name.toHtmlEscaped(), ui::size(r.size)));
    if (i.probe.targetVolts >= 0) {
        const bool low = i.probe.targetVolts < 1.6;
        line(tr("Voltage"), QStringLiteral("<span style='color:%1'>%2 V</span>").arg((low ? Theme::colors().danger : Theme::colors().text).name()).arg(i.probe.targetVolts, 0, 'f', 2));
    }
    if (i.bootloaderVersion) line(tr("Bootloader"), QStringLiteral("%1.%2").arg(i.bootloaderVersion >> 4).arg(i.bootloaderVersion & 15));
    line(tr("Probe"), QStringLiteral("%1 %2").arg(i.probe.name, i.probe.firmware));
    if (!i.uid.isEmpty()) line(tr("Unique ID"), QStringLiteral("<span style='font-family:Consolas; font-size:8pt'>%1</span>").arg(QString::fromLatin1(i.uid.toHex(' ').toUpper()).replace(17, 1, "<br>")));
    m_details->setText(t + "</table>");
}

} // namespace ast
