#include "ShellWindow.h"
#include "Stm32Window.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QMenuBar>
#include <QSettings>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#ifdef _WIN32
#include <windows.h>
#include <dbt.h>
#endif

namespace ast {

ShellWindow::ShellWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowIcon(Icons::appIcon());
    m_stm8 = new MainWindow;
    m_stm32 = new Stm32Window;
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_stm8);
    m_stack->addWidget(m_stm32);
    setCentralWidget(m_stack);
    m_stm8->menuBar()->setCornerWidget(familySwitch(Stm8));
    m_stm32->menuBar()->setCornerWidget(familySwitch(Stm32));

    connect(m_stm8, &QWidget::windowTitleChanged, this, &ShellWindow::updateTitle);
    connect(m_stm32, &QWidget::windowTitleChanged, this, &ShellWindow::updateTitle);
    connect(m_stm8, &MainWindow::themeChanged, m_stm32, &Stm32Window::applyTheme);
    connect(m_stm32, &Stm32Window::themeToggleRequested, m_stm8, &MainWindow::toggleTheme);
    // A project opens in the workspace it was made in.
    connect(m_stm8, &MainWindow::stm32ProjectOpened, this, [this](const QString &p) { setFamily(Stm32); m_stm32->openPath(p); });
    connect(m_stm32, &Stm32Window::stm8ProjectOpened, this, [this](const QString &p) { setFamily(Stm8); m_stm8->openPath(p); });
    connect(m_stm32, &Stm32Window::quitRequested, this, &QWidget::close);
    m_deviceChange = new QTimer(this);
    m_deviceChange->setSingleShot(true);
    m_deviceChange->setInterval(500); // Windows sends several messages for one device
    connect(m_deviceChange, &QTimer::timeout, m_stm32, &Stm32Window::rescan);

    QSettings s;
    // Before the STM32 workspace existed, the STM8 window stored the geometry.
    if (!restoreGeometry(s.value("shell/geometry", s.value("geometry")).toByteArray())) resize(1440, 900);
    setFamily(s.value("shell/family").toString() == "stm32" ? Stm32 : Stm8);
}

QWidget *ShellWindow::familySwitch(Family active) {
    auto *w = new QWidget;
    auto *outer = new QHBoxLayout(w);
    outer->setContentsMargins(0, 2, 10, 0);
    auto *box = new QFrame;
    box->setObjectName("segments");
    outer->addWidget(box);
    auto *l = new QHBoxLayout(box);
    l->setContentsMargins(2, 2, 2, 2);
    l->setSpacing(2);
    for (Family f : {Stm8, Stm32}) {
        auto *b = new QToolButton;
        b->setText(f == Stm8 ? "STM8" : "STM32");
        b->setObjectName("segment");
        b->setCheckable(true);
        b->setChecked(f == active);
        b->setToolTip(f == Stm8 ? tr("STM8 devices over SWIM  (Ctrl+Shift+8)") : tr("STM32 devices over SWD, JTAG, UART, USB…  (Ctrl+Shift+3)"));
        b->setFocusPolicy(Qt::NoFocus);
        // Each workspace has its own switch, which always shows that workspace.
        connect(b, &QToolButton::clicked, this, [this, f, b, active] { b->setChecked(f == active); setFamily(f); });
        if (f != active) b->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | (f == Stm8 ? Qt::Key_8 : Qt::Key_3)));
        l->addWidget(b);
    }
    return w;
}

ShellWindow::Family ShellWindow::family() const { return m_stack->currentIndex() ? Stm32 : Stm8; }

void ShellWindow::setFamily(Family f) {
    m_stack->setCurrentIndex(f);
    updateTitle();
}

void ShellWindow::setPersistSettings(bool on) {
    m_persist = on;
    m_stm8->setPersistSettings(on);
    m_stm32->setPersistSettings(on);
}

void ShellWindow::updateTitle() { setWindowTitle(m_stack->currentWidget()->windowTitle()); }

void ShellWindow::closeEvent(QCloseEvent *e) {
    // Each workspace may ask about a running operation. The hidden one first: its answer is needed too.
    const int current = m_stack->currentIndex();
    for (int i : {1 - current, current}) {
        QCloseEvent ask;
        QCoreApplication::sendEvent(m_stack->widget(i), &ask);
        if (!ask.isAccepted()) { e->ignore(); return; }
    }
    if (m_persist) {
        QSettings s;
        s.setValue("shell/geometry", saveGeometry());
        s.setValue("shell/family", family() == Stm32 ? "stm32" : "stm8");
    }
    e->accept();
}

bool ShellWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result) {
#ifdef _WIN32
    if (type == "windows_generic_MSG" && static_cast<MSG *>(message)->message == WM_DEVICECHANGE) m_deviceChange->start();
#endif
    return QMainWindow::nativeEvent(type, message, result);
}

} // namespace ast
