#pragma once
#include <QMainWindow>

class QStackedWidget;
class QTimer;

namespace ast {

class MainWindow;
class Stm32Window;

/// Top-level window with the STM8 and the STM32 workspace.
class ShellWindow : public QMainWindow {
    Q_OBJECT
public:
    enum Family { Stm8, Stm32 };
    explicit ShellWindow(QWidget *parent = nullptr);
    MainWindow *stm8() const { return m_stm8; }
    Stm32Window *stm32() const { return m_stm32; }
    void setFamily(Family f);
    Family family() const;
    void setPersistSettings(bool on);

protected:
    void closeEvent(QCloseEvent *e) override;
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;

private:
    void updateTitle();
    QWidget *familySwitch(Family active);
    QStackedWidget *m_stack;
    MainWindow *m_stm8;
    Stm32Window *m_stm32;
    QTimer *m_deviceChange;
    bool m_persist = true;
};

} // namespace ast
