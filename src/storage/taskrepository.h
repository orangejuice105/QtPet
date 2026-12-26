#ifndef TASKREPOSITORY_H
#define TASKREPOSITORY_H

#include <optional>
#include <QList>
#include <QString>
#include "tasks/taskitem.h"

class QSqlDatabase;
class QSqlError;

class TaskRepository
{
public:
    static constexpr int kCurrentSchemaVersion = 2; //当前支持的库版本号
    static constexpr int kDefaultBusyTimeoutMs = 300; //默认锁等待上限（300ms）
    explicit TaskRepository(const QString& dbPath = QString(), int busyTimeoutMs = kDefaultBusyTimeoutMs);

    ~TaskRepository();
    TaskRepository(const TaskRepository&) = delete;
    TaskRepository& operator=(const TaskRepository&) = delete;

    static QString defaultDatabasePath(); //默认数据库文件路径
    QString databasePath() const; //查询路径
    bool isOpen() const; //是否已打开

    StorageError open(); //打开数据库
    void close(); //关闭数据库

    StorageError loadAllTasks(QList<TaskItem>* outTasks) const; //读取全部任务
    StorageError findTaskById(const QString& id, std::optional<TaskItem>* outTask) const; //按 ID 查单条

    StorageError insertTask(const TaskItem& task); //新增任务
    StorageError updateTask(const TaskItem& task); //更新任务
    StorageError removeTask(const QString& id); //删除任务

private:
    QString dbPath_; //数据库路径
    QString connectionName_; //唯一连接名
    int busyTimeoutMs_ = kDefaultBusyTimeoutMs; //锁等待毫秒数
    bool isOpen_ = false; //已打开标记

    StorageError ensureSchemaUpToDate(QSqlDatabase& db); //检查并升级库版本
    StorageError createVerifiedBackup(QSqlDatabase& db, int fromVersion, QString* outBackupPath) const; //升级前创建并验证快照备份
    StorageError applyMigrationStep(QSqlDatabase& db, int targetVersion); //执行单步版本迁移
    static StorageError classifySqlError(const QSqlError& sqlError, const QString& fallbackMessage); //将 QSqlError 归类为 StorageError
    static bool isMemoryDatabasePath(const QString& path); //判断是否为 :memory: 内存库
};

#endif // TASKREPOSITORY_H
