#include "ui/petwindow.h"
#include "assistant/focustimer.h"
#include "ui/assistantpanel.h"
#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    //给整个 Qt 程序登记一个全局的“组织名”和“软件名”
    QCoreApplication::setOrganizationName(QStringLiteral("QtPet"));
    QCoreApplication::setApplicationName(QStringLiteral("QtPet"));

    FocusTimer focusTimer;
    PetWindow petWindow;
    AssistantPanel assistantPanel;

    //入口打开线,打开面板
    QObject::connect(&petWindow,&PetWindow::openAssistantRequested,&assistantPanel,[&assistantPanel](){
        if(assistantPanel.isMinimized()){
            assistantPanel.showNormal();
        }
        assistantPanel.show();
        assistantPanel.raise();
        assistantPanel.activateWindow();
    });

    //面板操作 -> 番茄钟核心
    QObject::connect(&assistantPanel,&AssistantPanel::startFocusRequested,&focusTimer,[&focusTimer](int durationSeconds) { focusTimer.startFocus(durationSeconds); });
    QObject::connect(&assistantPanel,&AssistantPanel::startBreakRequested,&focusTimer,[&focusTimer](int durationSeconds) { focusTimer.startBreak(durationSeconds); });
    QObject::connect(&assistantPanel,&AssistantPanel::cancelRequested,&focusTimer,&FocusTimer::cancel);

    //番茄钟核心 -> 面板状态与倒计时同步
    QObject::connect(&focusTimer,&FocusTimer::phaseChanged,&assistantPanel,&AssistantPanel::updatePhase);
    QObject::connect(&focusTimer,&FocusTimer::remainingChanged,&assistantPanel,&AssistantPanel::updateRemaining);

    //专注到期 -> 多接收者广播（面板 + 桌宠/托盘）
    QObject::connect(&focusTimer,&FocusTimer::breakDue,&assistantPanel,[&assistantPanel](){
        assistantPanel.showReminder(QStringLiteral("专注完成啦，点击「开始休息」放松一下吧～"));
    });
    QObject::connect(&focusTimer,&FocusTimer::breakDue,&petWindow,[&petWindow](){
        petWindow.handleAssistantReminder(QStringLiteral("该休息啦~"));
    });

    //休息结束 -> 多接收者广播（面板 + 桌宠/托盘）
    QObject::connect(&focusTimer,&FocusTimer::breakFinished,&assistantPanel,[&assistantPanel](){
        assistantPanel.showReminder(QStringLiteral("休息结束啦，准备好开始下一轮专注了吗？"));
    });
    QObject::connect(&focusTimer,&FocusTimer::breakFinished,&petWindow,[&petWindow](){
        petWindow.handleAssistantReminder(QStringLiteral("休息结束啦~"));
    });

    petWindow.show();
    return QApplication::exec();
}
