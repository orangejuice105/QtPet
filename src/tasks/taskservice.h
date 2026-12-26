#ifndef TASKSERVICE_H
#define TASKSERVICE_H

#include <optional>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include "storage/taskrepository.h"
#include "tasks/taskitem.h"

class TaskService : public QObject
{
    Q_OBJECT
public:
    static constexpr int kReminderCheckIntervalMs = 1000; //提醒检查心跳间隔
    static constexpr int kMaxTitleCodePoints = 200; //标题最大 Unicode 码点数

    explicit TaskService(TaskRepository& repository, QObject* parent = nullptr);

    StorageError initialize(std::optional<qint64> nowUtcMs = std::nullopt); //启动加载与逾期汇总

    const QList<TaskItem>& tasks() const; //只读任务缓存
    QList<TaskItem> pendingDueTasks(std::optional<qint64> nowUtcMs = std::nullopt) const; //当前未确认到期列表
    bool isReminderTimerActive() const; //定时器运行状态

    //新建
    StorageError createTask(const QString& rawTitle, std::optional<qint64> dueUtcMs = std::nullopt, TaskItem* outCreated = nullptr, std::optional<qint64> nowUtcMs = std::nullopt);
    //编辑(含改期)
    StorageError editTask(const QString& id, const QString& rawTitle, std::optional<qint64> newDueUtcMs, std::optional<qint64> nowUtcMs = std::nullopt);
    //设完成
    StorageError setTaskCompleted(const QString& id, bool done, std::optional<qint64> nowUtcMs = std::nullopt);
    //确认提醒
    StorageError acknowledgeReminder(const QString& id, qint64 expectedDueUtcMs, std::optional<qint64> nowUtcMs = std::nullopt);
    //删除
    StorageError removeTask(const QString& id);

    QList<TaskItem> checkDueReminders(std::optional<qint64> nowUtcMs = std::nullopt); //触发一次到期检查

signals:
    void tasksLoaded(const QList<TaskItem>& tasks); //初始加载信号
    void taskInserted(const TaskItem& task); //新增信号
    void taskUpdated(const TaskItem& task); //更新信号
    void taskRemoved(const QString& id); //删除信号
    void reminderDue(const TaskItem& task); //单条提醒到期
    void overdueSummaryReady(const QList<TaskItem>& overdueTasks); //启动逾期汇总信号

private:
    TaskRepository& repository_; //仓储引用
    QList<TaskItem> tasks_; //已提交任务缓存
    QHash<QString, qint64> notifiedDueKeys_; //驻留去重表
    QTimer reminderTimer_; //提醒定时器

    static qint64 resolveNowUtcMs(std::optional<qint64> nowUtcMs); //规范化当前 UTC 毫秒
    static StorageError normalizeTitle(const QString& rawTitle, QString* outNormalized); //校验并修剪标题
    int findTaskIndex(const QString& id) const; //按 ID 查缓存下标
    void insertIntoCacheOrdered(const TaskItem& task); //按序插入缓存
    void updateReminderTimer(); //启停提醒定时器
};

#endif // TASKSERVICE_H
