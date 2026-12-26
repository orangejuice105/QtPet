#include "taskservice.h"
#include <QDateTime>
#include <QUuid>

TaskService::TaskService(TaskRepository& repository, QObject* parent) : QObject(parent), repository_(repository){
    //配置周期定时器
    reminderTimer_.setSingleShot(false);
    reminderTimer_.setInterval(kReminderCheckIntervalMs);
    connect(&reminderTimer_, &QTimer::timeout, this, [this]() { checkDueReminders(); });
}

qint64 TaskService::resolveNowUtcMs(std::optional<qint64> nowUtcMs){
    if(nowUtcMs.has_value())return *nowUtcMs;
    return QDateTime::currentMSecsSinceEpoch();
}

StorageError TaskService::normalizeTitle(const QString& rawTitle, QString* outNormalized){
    if(outNormalized == nullptr){
        return {TaskErrorCode::InvalidInput, QStringLiteral("输出标题指针为空")};
    }

    if(rawTitle.contains(QChar(u'\0'))){
        return {TaskErrorCode::InvalidInput, QStringLiteral("任务标题包含非法空字符")};
    }

    //去掉空白首尾
    const QString trimmed = rawTitle.trimmed();

    //精确数Unicode码点数
    const qsizetype codePoints = trimmed.toUcs4().size();

    if(codePoints < 1 || codePoints > kMaxTitleCodePoints){
        return {TaskErrorCode::InvalidInput, QStringLiteral("任务标题长度需在 1 到 200 个字符之间")};
    }

    //写回
    *outNormalized = trimmed;

    return {};
}

const QList<TaskItem>& TaskService::tasks() const{
    return tasks_;
}

bool TaskService::isReminderTimerActive() const{
    return reminderTimer_.isActive();
}

int TaskService::findTaskIndex(const QString& id) const{
    for(int i = 0;i < tasks_.size();i++){
        if(tasks_.at(i).id == id){
            return i;
        }
    }
    return -1;
}

void TaskService::insertIntoCacheOrdered(const TaskItem& task){
    int insertIndex = tasks_.size(); //默认插在末尾

    for(int i = 0;i < tasks_.size();i++){
        if(tasks_.at(i).createdUtcMs > task.createdUtcMs || (tasks_.at(i).createdUtcMs == task.createdUtcMs && tasks_.at(i).id > task.id)){
            insertIndex = i;
            break;
        }
    }
    tasks_.insert(insertIndex,task);
}

void TaskService::updateReminderTimer(){
    bool hasPendingWatch = false; //是否存在守候提醒

    for (const TaskItem& task : tasks_){
        if(task.done || !task.dueUtcMs.has_value() || task.ackUtcMs.has_value()){
            continue;
        }

        //是否已经播报过
        const bool alreadyNotified = notifiedDueKeys_.contains(task.id) && (notifiedDueKeys_.value(task.id) == *task.dueUtcMs);

        if(!alreadyNotified){
            hasPendingWatch = true;
            break;
        }
    }

    if(hasPendingWatch){
        if(!reminderTimer_.isActive()){
            reminderTimer_.start();
        }
    }
    else{
        reminderTimer_.stop();
    }
}

QList<TaskItem> TaskService::pendingDueTasks(std::optional<qint64> nowUtcMs) const{
    //算当前时刻
    const qint64 nowMs = resolveNowUtcMs(nowUtcMs);

    QList<TaskItem> dueList;
    for(const TaskItem& task : tasks_){
        if(task.isDueAt(nowMs)){
            dueList.append(task);
        }
    }
    return dueList;
}

StorageError TaskService::initialize(std::optional<qint64> nowUtcMs){
    //确保数据库已打开
    if(!repository_.isOpen()){
        StorageError openErr = repository_.open();
        if(!openErr.ok()){
            return openErr;
        }
    }

    //加载全量快照
    QList<TaskItem> loaded;
    StorageError loadErr = repository_.loadAllTasks(&loaded);
    if(!loadErr.ok()){
        return loadErr;
    }

    //改内部状态
    tasks_ = loaded;
    notifiedDueKeys_.clear();
    const qint64 nowMs = resolveNowUtcMs(nowUtcMs);
    QList<TaskItem> overdueTasks;
    for(const TaskItem& task : tasks_){
        if(task.isDueAt(nowMs)){
            overdueTasks.append(task);
            notifiedDueKeys_.insert(task.id,*task.dueUtcMs);
        }
    }
    updateReminderTimer();

    //对外发出信号
    emit tasksLoaded(tasks_);
    if(!overdueTasks.isEmpty()){
        emit overdueSummaryReady(overdueTasks);
    }

    return {};
}

QList<TaskItem> TaskService::checkDueReminders(std::optional<qint64> nowUtcMs){
    const qint64 nowMs = resolveNowUtcMs(nowUtcMs);

    QList<TaskItem> newlyDue;
    for(const TaskItem& task : tasks_){
        if(!task.isDueAt(nowMs))continue;

        //查去重本
        const bool alreadyNotified = notifiedDueKeys_.contains(task.id) &&
                                     (notifiedDueKeys_.value(task.id) == *task.dueUtcMs);
        if(alreadyNotified)continue;

        notifiedDueKeys_.insert(task.id,*task.dueUtcMs);
        newlyDue.append(task);
    }
    if(!newlyDue.isEmpty()){
        updateReminderTimer();
    }

    for(const TaskItem& task : newlyDue){
        emit reminderDue(task);
    }

    return newlyDue;
}

StorageError TaskService::createTask(const QString& rawTitle, std::optional<qint64> dueUtcMs, TaskItem* outCreated, std::optional<qint64> nowUtcMs){
    //校验标题
    QString normalizedTitle;
    const StorageError titleErr = normalizeTitle(rawTitle,&normalizedTitle);
    if(!titleErr.ok()){
        return titleErr;
    }

    //组装新任务
    TaskItem item;
    const qint64 nowMs = resolveNowUtcMs(nowUtcMs);
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.createdUtcMs = nowMs;
    item.title = normalizedTitle;
    item.done = false;
    item.dueUtcMs = dueUtcMs;

    //落盘入库
    const StorageError insertErr = repository_.insertTask(item);
    if(!insertErr.ok()){
        return insertErr;
    }

    //提交成功后再改内存+发通知
    insertIntoCacheOrdered(item);
    updateReminderTimer();
    if(outCreated != nullptr){
        *outCreated = item;
    }
    emit taskInserted(item);
    checkDueReminders(nowMs);

    return {};
}

StorageError TaskService::removeTask(const QString& id){
    //防空ID
    if(id.trimmed().isEmpty()){
        return {TaskErrorCode::InvalidInput, QStringLiteral("任务 ID 不能为空")};
    }

    //先交仓储删除
    const StorageError removeErr = repository_.removeTask(id);
    if(!removeErr.ok()){
        return removeErr;
    }

    //提交成功后清理缓存与去重表
    const int idx = findTaskIndex(id);
    if(idx >= 0){
        tasks_.removeAt(idx);
    }
    notifiedDueKeys_.remove(id);
    updateReminderTimer();

    //发删除信号
    emit taskRemoved(id);

    return {};
}

StorageError TaskService::editTask(const QString& id, const QString& rawTitle, std::optional<qint64> newDueUtcMs, std::optional<qint64> nowUtcMs){
    //校验标题
    QString normalizedTitle;
    const StorageError titleErr = normalizeTitle(rawTitle,&normalizedTitle);
    if(!titleErr.ok()){
        return titleErr;
    }

    //找缓存下标
    const int idx = findTaskIndex(id);
    if(idx < 0){
        return {TaskErrorCode::NotFound, QStringLiteral("未找到目标待办任务")};
    }

    //改副本
    TaskItem updated = tasks_.at(idx);
    const bool dueChanged = (updated.dueUtcMs != newDueUtcMs);
    updated.title = normalizedTitle;
    if(dueChanged){
        updated.dueUtcMs = newDueUtcMs;
        updated.ackUtcMs = std::nullopt;
    }

    //落盘提交
    const StorageError updateErr = repository_.updateTask(updated);
    if(!updateErr.ok()){
        return updateErr;
    }

    //成功后同步
    tasks_[idx] = updated;
    if(dueChanged){
        notifiedDueKeys_.remove(id);
    }
    updateReminderTimer();
    emit taskUpdated(updated);
    checkDueReminders(resolveNowUtcMs(nowUtcMs));

    return {};
}

StorageError TaskService::setTaskCompleted(const QString& id, bool done, std::optional<qint64> nowUtcMs){
    //找下标
    const int idx = findTaskIndex(id);
    if (idx < 0) {
        return {TaskErrorCode::NotFound, QStringLiteral("未找到目标待办任务")};
    }

    //无变化则跳过
    if(tasks_.at(idx).done == done)return {};

    //改副本并落盘
    TaskItem updated = tasks_.at(idx);
    updated.done = done;

    StorageError updateErr = repository_.updateTask(updated);
    if(!updateErr.ok()){
        return updateErr;
    }

    //成功后同步
    tasks_[idx] = updated;
    if(updated.done){
        notifiedDueKeys_.remove(id);

    }
    updateReminderTimer();
    emit taskUpdated(updated);
    if(!updated.done){
        checkDueReminders(resolveNowUtcMs(nowUtcMs));
    }

    return {};
}

StorageError TaskService::acknowledgeReminder(const QString& id, qint64 expectedDueUtcMs, std::optional<qint64> nowUtcMs){
    //找下标
    const int idx = findTaskIndex(id);
    if (idx < 0) {
        return {TaskErrorCode::NotFound, QStringLiteral("未找到目标待办任务")};
    }

    //取副本并核对提醒时刻
    TaskItem updated = tasks_.at(idx);
    if(!updated.dueUtcMs.has_value() || (*updated.dueUtcMs != expectedDueUtcMs)){
        return {TaskErrorCode::StaleAck, QStringLiteral("提醒时间已变更，旧确认已失效")};
    }

    //已确认幂等返回
    if(updated.ackUtcMs.has_value())return {};

    //写确认时刻并落盘
    updated.ackUtcMs = resolveNowUtcMs(nowUtcMs);
    StorageError updateErr = repository_.updateTask(updated);
    if(!updateErr.ok()){
        return updateErr;
    }

    //成功后同步
    tasks_[idx] = updated;
    updateReminderTimer();
    emit taskUpdated(updated);

    return {};
}

























