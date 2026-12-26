#pragma once
#include <QString>
#include <QWidget>
#include "assistant/focustimer.h"
#include <optional>
#include <QList>
#include "tasks/taskitem.h"

class QLabel;
class QPushButton;
class QSpinBox;
class QCheckBox;
class QDateTimeEdit;
class QLineEdit;
class QListView;
class TaskListModel;

class AssistantPanel : public QWidget{
    Q_OBJECT

public:
    explicit AssistantPanel(QWidget *parent = nullptr);

    void updatePhase(FocusPhase phase); //刷新阶段显示
    void updateRemaining(int remainingSeconds); //刷新倒计时
    void showReminder(const QString& message); //显示提醒

    void setTaskModel(TaskListModel* model); //绑定待办列表模型
    void showTaskError(const QString& message); //显示错误
    void clearTaskError(); //清空错误
    void clearTaskDraft(); //清空新建草稿
    void updatePendingDueSummary(const QList<TaskItem>& pendingTasks); //刷新待确认提醒摘要

signals:
    void startFocusRequested(int durationSeconds); //请求开始专注
    void startBreakRequested(int durationSeconds); //请求开始休息
    void cancelRequested(); //请求取消

    void createTaskRequested(const QString& rawTitle, std::optional<qint64> dueUtcMs); //请求新建
    void editTaskRequested(const QString& id, const QString& rawTitle, std::optional<qint64> dueUtcMs); //请求编辑
    void toggleTaskDoneRequested(const QString& id, bool done); //请求切完成
    void acknowledgeTaskRequested(const QString& id, qint64 expectedDueUtcMs); //请求确认
    void removeTaskRequested(const QString& id); //请求删除

private:
    QLabel* phaseLabel_ = nullptr; //阶段标签
    QLabel* countdownLabel_ = nullptr; //倒计时标签
    QLabel* reminderLabel_ = nullptr; //提醒文案标签
    QLabel* pendingDueLabel_ = nullptr; //待确认摘要标签
    QLabel* taskErrorLabel_ = nullptr; //错误红字标签

    QSpinBox* focusSecondsSpin_ = nullptr; //专注秒数输入框
    QSpinBox* breakSecondsSpin_ = nullptr; //休息秒数输入框

    QPushButton* startFocusButton_ = nullptr; //开始专注按钮
    QPushButton* startBreakButton_ = nullptr; //开始休息按钮
    QPushButton* cancelButton_ = nullptr; //取消按钮
    QPushButton* addTaskButton_  = nullptr; //新建
    QPushButton* saveTaskButton_ = nullptr; //保存
    QPushButton* toggleDoneButton_ = nullptr; //切完成
    QPushButton* ackTaskButton_ = nullptr; //确认提醒
    QPushButton* deleteTaskButton_ = nullptr; //删除

    void setupUi(); //搭建界面布局
    static QString formatDuration(int totalSeconds); //秒数格式化为 MM:SS

    TaskListModel* taskModel_ = nullptr; //你刚写好的待办列表模型
    QListView* taskListView_ = nullptr; //待办列表视图框
    QLineEdit* taskTitleEdit_ = nullptr; //单行标题输入框
    QCheckBox* dueEnabledCheck_ = nullptr; //启用提醒勾选框
    QDateTimeEdit* dueDateTimeEdit_ = nullptr; //本地日期时间选择器

    std::optional<TaskItem> selectedTask() const; //取当前选中任务
    std::optional<qint64> currentInputDueUtcMs() const; //取输入框 UTC 毫秒
    void syncTaskEditorFromSelection(); //选中同步回填编辑区
};


