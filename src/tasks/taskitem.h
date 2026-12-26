#ifndef TASKITEM_H
#define TASKITEM_H

#include <optional>
#include <QString>
#include <QtGlobal>

//错误码
enum class TaskErrorCode{
    None, //成功
    InvalidInput, //标题为空/超长/含 NUL、时间无效等输入校验不通过
    NotFound, //按 ID 找不到对应任务
    StaleAck, //迟到的确认携带的旧提醒时刻已过期，不能误确认刚改期的任务
    DriverUnavailable, //缺少 QSQLITE 数据库驱动
    SchemaTooNew, //磁盘数据库版本高于当前程序支持版本，停止写入
    DatabaseLocked, //SQLite 锁忙 / 锁超时
    StorageError //目录不可写、只读、迁移失败、损坏等其他存储错误
};

//错误结果结构体
struct StorageError{
    TaskErrorCode code = TaskErrorCode::None;
    QString message; //面向用户的错误说明
    bool ok() const { return code == TaskErrorCode::None; }
};

//待办值结构体
struct TaskItem{
    QString id; //稳定唯一标识
    qint64 createdUtcMs = 0; //创建 UTC 毫秒时间戳
    QString title; //规范化后的任务标题
    bool done = false; //是否已完成
    std::optional<qint64> dueUtcMs; //一次性提醒 UTC 毫秒时刻
    std::optional<qint64> ackUtcMs; //提醒已确认 UTC 毫秒时刻

    bool hasDue() const{return dueUtcMs.has_value();} //是否有提醒
    bool isAcknowledged() const{return ackUtcMs.has_value();} //是否已确认
    bool isDueAt(qint64 nowUtcMs) const{return !done && dueUtcMs.has_value() && !ackUtcMs.has_value() && (*dueUtcMs <= nowUtcMs);} //是否在某时刻到期
    bool operator==(const TaskItem& other) const{
        return id == other.id && createdUtcMs == other.createdUtcMs &&
        title == other.title && done == other.done && dueUtcMs == other.dueUtcMs
        && ackUtcMs == other.ackUtcMs;
    }
};

#endif // TASKITEM_H
