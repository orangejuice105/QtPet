#include "assistant/focustimer.h"
#include "storage/taskrepository.h"
#include "tasks/taskservice.h"
#include "ui/assistantpanel.h"
#include "ui/petwindow.h"
#include "ui/tasklistmodel.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QMessageBox>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    //给整个 Qt 程序登记一个全局的“组织名”和“软件名”
    QCoreApplication::setOrganizationName(QStringLiteral("QtPet"));
    QCoreApplication::setApplicationName(QStringLiteral("QtPet"));

    //启用服务前在用户数据目录获取长持有单实例锁（确保同一目录只有一个主动提醒源）
    const QString dbPath = TaskRepository::defaultDatabasePath();
    const QString dataDirPath = QFileInfo(dbPath).dir().absolutePath();
    QDir dataDir(dataDirPath);
    if(dbPath.isEmpty() || (!dataDir.exists() && !dataDir.mkpath(QStringLiteral(".")))){
        QMessageBox::warning(
            nullptr,
            QStringLiteral("无法准备数据目录"),
            QStringLiteral("无法创建或访问应用数据目录：\n%1").arg(dataDirPath));
        return 1;
    }

    QLockFile instanceLock(dataDir.filePath(QStringLiteral("qtpet.lock")));
    instanceLock.setStaleLockTime(0); //只要首个实例存活，永不抢占其锁
    if(!instanceLock.tryLock(100)){
        if(instanceLock.error() == QLockFile::LockFailedError){
            QMessageBox::information(
                nullptr,
                QStringLiteral("QtPet 已在运行"),
                QStringLiteral("当前用户数据目录已有 QtPet 实例在运行，请在系统托盘中查看。"));
            return 0;
        }
        QMessageBox::warning(
            nullptr,
            QStringLiteral("无法创建单实例锁"),
            QStringLiteral("锁目录不可写或无权限，无法启动：\n%1").arg(dataDirPath));
        return 1;
    }

    //按“核心服务在前、独立窗口在后”声明，确保退出时窗口先析构断线、核心后析构
    TaskRepository taskRepository(dbPath);
    TaskService taskService(taskRepository);
    TaskListModel taskListModel;
    FocusTimer focusTimer;
    PetWindow petWindow;
    AssistantPanel assistantPanel;

    assistantPanel.setTaskModel(&taskListModel);

    //入口打开线：从桌宠右键或托盘菜单打开助手面板
    QObject::connect(&petWindow,&PetWindow::openAssistantRequested,&assistantPanel,[&assistantPanel](){
        if(assistantPanel.isMinimized()){
            assistantPanel.showNormal();
        }
        assistantPanel.show();
        assistantPanel.raise();
        assistantPanel.activateWindow();
    });

    //番茄钟：面板操作 -> 番茄钟核心
    QObject::connect(&assistantPanel,&AssistantPanel::startFocusRequested,&focusTimer,[&focusTimer](int durationSeconds) { focusTimer.startFocus(durationSeconds); });
    QObject::connect(&assistantPanel,&AssistantPanel::startBreakRequested,&focusTimer,[&focusTimer](int durationSeconds) { focusTimer.startBreak(durationSeconds); });
    QObject::connect(&assistantPanel,&AssistantPanel::cancelRequested,&focusTimer,&FocusTimer::cancel);

    //番茄钟：核心 -> 面板状态与倒计时同步
    QObject::connect(&focusTimer,&FocusTimer::phaseChanged,&assistantPanel,&AssistantPanel::updatePhase);
    QObject::connect(&focusTimer,&FocusTimer::remainingChanged,&assistantPanel,&AssistantPanel::updateRemaining);

    //番茄钟专注到期 -> 多接收者广播（面板 + 桌宠/托盘）
    QObject::connect(&focusTimer,&FocusTimer::breakDue,&assistantPanel,[&assistantPanel](){
        assistantPanel.showReminder(QStringLiteral("专注完成啦，点击「开始休息」放松一下吧～"));
    });
    QObject::connect(&focusTimer,&FocusTimer::breakDue,&petWindow,[&petWindow](){
        petWindow.handleAssistantReminder(QStringLiteral("该休息啦~"));
    });

    //番茄钟休息结束 -> 多接收者广播（面板 + 桌宠/托盘）
    QObject::connect(&focusTimer,&FocusTimer::breakFinished,&assistantPanel,[&assistantPanel](){
        assistantPanel.showReminder(QStringLiteral("休息结束啦，准备好开始下一轮专注了吗？"));
    });
    QObject::connect(&focusTimer,&FocusTimer::breakFinished,&petWindow,[&petWindow](){
        petWindow.handleAssistantReminder(QStringLiteral("休息结束啦~"));
    });

    //待办 组 A：TaskService 已提交变更 -> TaskListModel 内存投影同步
    QObject::connect(&taskService,&TaskService::tasksLoaded,&taskListModel,&TaskListModel::setTasks);
    QObject::connect(&taskService,&TaskService::taskInserted,&taskListModel,&TaskListModel::onTaskInserted);
    QObject::connect(&taskService,&TaskService::taskUpdated,&taskListModel,&TaskListModel::onTaskUpdated);
    QObject::connect(&taskService,&TaskService::taskRemoved,&taskListModel,&TaskListModel::onTaskRemoved);

    //待办 组 B：任何变更后刷新面板顶部的“待确认提醒”暖橙色摘要
    auto refreshPendingDue = [&taskService, &assistantPanel](){
        assistantPanel.updatePendingDueSummary(taskService.pendingDueTasks());
    };
    QObject::connect(&taskService,&TaskService::tasksLoaded,&assistantPanel,[refreshPendingDue](const QList<TaskItem>&){ refreshPendingDue(); });
    QObject::connect(&taskService,&TaskService::taskInserted,&assistantPanel,[refreshPendingDue](const TaskItem&){ refreshPendingDue(); });
    QObject::connect(&taskService,&TaskService::taskUpdated,&assistantPanel,[refreshPendingDue](const TaskItem&){ refreshPendingDue(); });
    QObject::connect(&taskService,&TaskService::taskRemoved,&assistantPanel,[refreshPendingDue](const QString&){ refreshPendingDue(); });

    //待办 组 C：面板 5 个待办操作请求 -> 交由 TaskService 校验与落盘（失败保留草稿并出红字）
    QObject::connect(&assistantPanel,&AssistantPanel::createTaskRequested,&taskService,
                     [&taskService, &assistantPanel](const QString& rawTitle, std::optional<qint64> dueUtcMs){
                         const StorageError err = taskService.createTask(rawTitle, dueUtcMs);
                         if(err.ok()){
                             assistantPanel.clearTaskError();
                             assistantPanel.clearTaskDraft();
                         }
                         else{
                             assistantPanel.showTaskError(err.message);
                         }
                     });
    QObject::connect(&assistantPanel,&AssistantPanel::editTaskRequested,&taskService,
                     [&taskService, &assistantPanel](const QString& id, const QString& rawTitle, std::optional<qint64> dueUtcMs){
                         const StorageError err = taskService.editTask(id, rawTitle, dueUtcMs);
                         if(err.ok()){
                             assistantPanel.clearTaskError();
                         }
                         else{
                             assistantPanel.showTaskError(err.message);
                         }
                     });
    QObject::connect(&assistantPanel,&AssistantPanel::toggleTaskDoneRequested,&taskService,
                     [&taskService, &assistantPanel](const QString& id, bool done){
                         const StorageError err = taskService.setTaskCompleted(id, done);
                         if(err.ok()){
                             assistantPanel.clearTaskError();
                         }
                         else{
                             assistantPanel.showTaskError(err.message);
                         }
                     });
    QObject::connect(&assistantPanel,&AssistantPanel::acknowledgeTaskRequested,&taskService,
                     [&taskService, &assistantPanel](const QString& id, qint64 expectedDueUtcMs){
                         const StorageError err = taskService.acknowledgeReminder(id, expectedDueUtcMs);
                         if(err.ok()){
                             assistantPanel.clearTaskError();
                         }
                         else{
                             assistantPanel.showTaskError(err.message);
                         }
                     });
    QObject::connect(&assistantPanel,&AssistantPanel::removeTaskRequested,&taskService,
                     [&taskService, &assistantPanel](const QString& id){
                         const StorageError err = taskService.removeTask(id);
                         if(err.ok()){
                             assistantPanel.clearTaskError();
                         }
                         else{
                             assistantPanel.showTaskError(err.message);
                         }
                     });

    //待办 组 D：单条到期 & 启动逾期汇总 -> 多接收者广播（面板 + 桌宠/托盘）
    QObject::connect(&taskService,&TaskService::reminderDue,&assistantPanel,
                     [&assistantPanel, refreshPendingDue](const TaskItem& task){
                         refreshPendingDue();
                         assistantPanel.showReminder(QStringLiteral("待办提醒：%1").arg(task.title));
                     });
    QObject::connect(&taskService,&TaskService::reminderDue,&petWindow,
                     [&petWindow](const TaskItem& task){
                         petWindow.handleAssistantReminder(QStringLiteral("待办：%1").arg(task.title));
                     });
    QObject::connect(&taskService,&TaskService::overdueSummaryReady,&assistantPanel,
                     [&assistantPanel, refreshPendingDue](const QList<TaskItem>& overdueTasks){
                         refreshPendingDue();
                         assistantPanel.showReminder(
                             QStringLiteral("启动逾期汇总：有 %1 条待办提醒尚未确认，请及时查看。").arg(overdueTasks.size()));
                     });
    QObject::connect(&taskService,&TaskService::overdueSummaryReady,&petWindow,
                     [&petWindow](const QList<TaskItem>& overdueTasks){
                         petWindow.handleAssistantReminder(
                             QStringLiteral("有 %1 条逾期提醒~").arg(overdueTasks.size()));
                     });

    petWindow.show();

    //所有信号线全部接通且桌宠就绪后再初始化数据库，确保能完整接住 tasksLoaded 与 overdueSummaryReady
    const StorageError initErr = taskService.initialize();
    if(!initErr.ok()){
        assistantPanel.showTaskError(initErr.message);
        QMessageBox::warning(
            nullptr,
            QStringLiteral("任务数据库初始化失败"),
            QStringLiteral("%1\n\n数据库路径：%2").arg(initErr.message, dbPath));
    }

    return QApplication::exec();
}
