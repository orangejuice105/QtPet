#include "taskrepository.h"
#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QDateTime>
#include <QVariant>

namespace{
    //将按固定 6 列顺序查出的 SQLite 结果行翻译为 TaskItem 值对象
    TaskItem readTaskFromQuery(const QSqlQuery& query){
        TaskItem item;
        item.id = query.value(0).toString(); //第 0 列：任务唯一 UUID
        item.createdUtcMs = query.value(1).toLongLong(); //第 1 列：创建 UTC 毫秒时间戳（64 位整数防溢出）
        item.title = query.value(2).toString(); //第 2 列：任务标题
        item.done = (query.value(3).toInt() != 0); //第 3 列：SQLite 无原生 bool，0/1 转 bool
        if(!query.value(4).isNull()){
            item.dueUtcMs = query.value(4).toLongLong(); //第 4 列：非 NULL 时填入一次性提醒 UTC 毫秒时刻
        }
        if(!query.value(5).isNull()){
            item.ackUtcMs = query.value(5).toLongLong(); //第 5 列：非 NULL 时填入提醒已确认 UTC 毫秒时刻
        }
        return item;
    }

    QVariant optionalInt64ToVariant(const std::optional<qint64>& value){
        return value.has_value() ? QVariant(*value) : QVariant();
    }
}

QString TaskRepository::defaultDatabasePath(){
    QString baseDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return baseDir.isEmpty() ? QString() : QDir(baseDir).filePath(QStringLiteral("tasks.db"));
}

bool TaskRepository::isMemoryDatabasePath(const QString& path){
    return path == QStringLiteral(":memory:");
}

TaskRepository::TaskRepository(const QString& dbPath, int busyTimeoutMs){
    //初始化数据库路径
    dbPath_ = dbPath.isEmpty() ? defaultDatabasePath() : dbPath;

    //初始化唯一连接名
    //QUuid::createUuid().toString(QUuid::WithoutBraces): 生成一段全球唯一的随机字符串
    connectionName_ = QStringLiteral("qtpet_tasks_") + QUuid::createUuid().toString(QUuid::WithoutBraces);

    //初始化锁等待毫秒数
    busyTimeoutMs_ = busyTimeoutMs > 0 ? busyTimeoutMs : kDefaultBusyTimeoutMs;
}

TaskRepository::~TaskRepository(){
    close();
}

QString TaskRepository::databasePath() const{
    return dbPath_;
}

bool TaskRepository::isOpen() const{
    return isOpen_;
}

StorageError TaskRepository::classifySqlError(const QSqlError& sqlError, const QString& fallbackMessage){
    //SQLite 原生错误码
    const QString nativeCode = sqlError.nativeErrorCode();
    //报错文本
    const QString detail = sqlError.text();

    //最终报错信息
    const QString message = detail.isEmpty() ? fallbackMessage : detail;

    bool isLocked = false; //是否属于数据库锁冲突
    //如果SQlite忙/锁错误，则是锁冲突
    if(nativeCode == QStringLiteral("5") || nativeCode == QStringLiteral("6")
        || detail.contains(QStringLiteral("locked"), Qt::CaseInsensitive)
        || detail.contains(QStringLiteral("busy"), Qt::CaseInsensitive)){
        isLocked = true;
    }

    if(isLocked){
        return StorageError{TaskErrorCode::DatabaseLocked, message};
    }
    return StorageError{TaskErrorCode::StorageError, message};
}

void TaskRepository::close(){
    isOpen_ = false;
    //判断是否还有叫 connectionName_ 的登记记录
    if(QSqlDatabase::contains(connectionName_)){
        {
            //传false避免再次打开.db文件
            QSqlDatabase db = QSqlDatabase::database(connectionName_, false);
            if(db.isOpen()){
                db.close();
            }
        }
        //离开作用域让db不在抓住句柄，然后注销
        QSqlDatabase::removeDatabase(connectionName_);
    }
}

StorageError TaskRepository::open(){
    if(isOpen_)return {};

    if(!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))){
        return {TaskErrorCode::DriverUnavailable, QStringLiteral("未找到 QSQLITE 数据库驱动")};
    }

    if(!isMemoryDatabasePath(dbPath_)){
        if(dbPath_.isEmpty()){
            return {TaskErrorCode::StorageError, QStringLiteral("数据库路径为空")};
        }

        //拿到数据库文件所在的父文件夹
        QDir dir = QFileInfo(dbPath_).dir();
        //如果文件夹不存在且建目录失败
        if (!dir.exists() && !dir.mkpath(QStringLiteral("."))){
            return {TaskErrorCode::StorageError, QStringLiteral("无法创建数据库目录")};
        }
    }

    //清理可能残留的同名连接
    if(QSqlDatabase::contains(connectionName_)){
        close();
    }

    StorageError result; //记录打开与版本校验结果，默认成功
    {
        //用独立块级作用域包住局部连接句柄 db，确保离开花括号时自动释放引用
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
        db.setDatabaseName(dbPath_); //指定 .db 文件路径或 :memory: 内存库
        db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=%1").arg(busyTimeoutMs_)); //设置锁等待短上限

        if (!db.open()){
            result = classifySqlError(db.lastError(), QStringLiteral("无法打开任务数据库"));
        }
        else{
            //显式执行 PRAGMA busy_timeout 作为锁等待超时双保险，并立即 finish 释放活动查询
            QSqlQuery pragmaQuery(db);
            pragmaQuery.exec(QStringLiteral("PRAGMA busy_timeout = %1").arg(busyTimeoutMs_));
            pragmaQuery.finish();
            //校验 PRAGMA user_version：新库建表、旧库备份后升级、高版本拒写
            result = ensureSchemaUpToDate(db);
        }
    } //离开作用域：db 与 pragmaQuery 析构，连接池引用计数归零

    if (!result.ok()){
        close(); //此时已无活跃句柄，安全注销连接零警告
        return result;
    }
    isOpen_ = true; //全部就绪，标记数据库已打开
    return result;
}

StorageError TaskRepository::ensureSchemaUpToDate(QSqlDatabase& db){
    //读取当前版本
    QSqlQuery versionQuery(db);
    if(!versionQuery.exec(QStringLiteral("PRAGMA user_version")) || !versionQuery.next()){
        return classifySqlError(versionQuery.lastError(), QStringLiteral("无法读取数据库版本号"));
    }

    const int currentVersion = versionQuery.value(0).toInt();
    versionQuery.finish();

    //版本太新
    if(currentVersion > kCurrentSchemaVersion){
        return {TaskErrorCode::SchemaTooNew, QStringLiteral("数据库版本(%1)高于当前支持版本(%2)，已停止写入").arg(currentVersion).arg(kCurrentSchemaVersion)};
    }

    //版本刚好
    if(currentVersion == kCurrentSchemaVersion){
        return {};
    }

    //需要建表或升级
    if(currentVersion < kCurrentSchemaVersion){
        //备份
        if(currentVersion > 0 && !isMemoryDatabasePath(dbPath_)){
            QString backupPath;
            StorageError backupErr = createVerifiedBackup(db, currentVersion, &backupPath);
            if(!backupErr.ok()){
                return backupErr;
            }
        }
        //建表升级
        for (int nextVersion = currentVersion + 1; nextVersion <= kCurrentSchemaVersion; ++nextVersion){
            StorageError stepErr = applyMigrationStep(db, nextVersion);
            if(!stepErr.ok()){
                return stepErr;
            }
        }
    }
    return {};
}

StorageError TaskRepository::createVerifiedBackup(QSqlDatabase& db, int fromVersion, QString* outBackupPath) const{
    //取 UTC 毫秒时间戳
    QString timestamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddHHmmsszzz"));
    //8位随机尾缀
    QString suffix = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    //组合成备份路径
    QString backupPath = QStringLiteral("%1.bak-v%2-%3-%4").arg(dbPath_).arg(fromVersion).arg(timestamp).arg(suffix);

    //让SQLite导出完整复印件
    QSqlQuery vacuumQuery(db);
    //用参数绑定写法（防路径里有空格/引号把 SQL 语法弄乱）
    vacuumQuery.prepare(QStringLiteral("VACUUM INTO :path"));
    vacuumQuery.bindValue(QStringLiteral(":path"), backupPath);

    if(!vacuumQuery.exec()){
        return classifySqlError(vacuumQuery.lastError(), QStringLiteral("创建数据库升级备份失败"));
    }
    vacuumQuery.finish();

    //打开复印件确保成功
    const QString verifyConnName = connectionName_ + QStringLiteral("_verify_") + suffix; //临时连接名
    StorageError verifyErr;
    {
        //连上刚导出的备份文件
        QSqlDatabase verifyDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), verifyConnName);
        verifyDb.setDatabaseName(backupPath);

        //判断能不能打开
        if(!verifyDb.open()){
            verifyErr = classifySqlError(verifyDb.lastError(), QStringLiteral("无法打开数据库备份文件"));
        }
        else{
            //建立查询对象
            QSqlQuery checkQuery(verifyDb);
            //执行失败或没读到结果行
            if(!checkQuery.exec(QStringLiteral("PRAGMA quick_check")) || !checkQuery.next()){
                verifyErr = classifySqlError(checkQuery.lastError(), QStringLiteral("无法校验数据库备份完整性"));
            }
            else{
                //取出第0列文字
                const QString checkText = checkQuery.value(0).toString();
                if(checkText.compare(QStringLiteral("ok"), Qt::CaseInsensitive) != 0){
                    verifyErr = StorageError{TaskErrorCode::StorageError, QStringLiteral("数据库备份健康检查未通过: ") + checkText};
                }
            }
            //释放查询句柄
            checkQuery.finish();
            verifyDb.close();
        }
    }
    //注销临时连接，防止连接池泄漏
    QSqlDatabase::removeDatabase(verifyConnName);

    //检查没通过则报错拦住升级
    if(!verifyErr.ok()){
        return verifyErr;
    }

    //通过把备份路径回传给调用方并返回成功
    if(outBackupPath != nullptr){
        *outBackupPath = backupPath;
    }
    return {};
}

StorageError TaskRepository::applyMigrationStep(QSqlDatabase& db, int targetVersion){
    if(!db.transaction()){
        return classifySqlError(db.lastError(), QStringLiteral("无法开启数据库迁移事务"));
    }

    StorageError stepError;

    {
        QSqlQuery query(db); //执行器
        if(targetVersion == 1){
            if(!query.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS tasks ("
                "id TEXT PRIMARY KEY NOT NULL, "
                "created_utc_ms INTEGER NOT NULL, "
                "title TEXT NOT NULL CHECK(length(title) >= 1 AND length(title) <= 200), "
                "done INTEGER NOT NULL CHECK(done IN (0, 1)), "
                "due_utc_ms INTEGER, "
                "ack_utc_ms INTEGER"
                    ")"))){
                stepError = classifySqlError(query.lastError(),QStringLiteral("创建 tasks 表失败"));
            }
        }
        else if(targetVersion == 2){
            if(!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_tasks_done_due ON tasks(done, due_utc_ms)"))){
                stepError = classifySqlError(query.lastError(),QStringLiteral("创建任务索引失败"));
            }
        }
        else{
            stepError = {TaskErrorCode::StorageError, QStringLiteral("未知的数据库迁移目标版本")};
        }

        if(stepError.ok()){
            if(!query.exec(QStringLiteral("PRAGMA user_version = %1").arg(targetVersion))){
                stepError = classifySqlError(query.lastError(),QStringLiteral("更新数据库版本号失败"));
            }
        }
        query.finish();
    }

    if(!stepError.ok()){
        db.rollback(); //撤销改动
        return stepError;
    }

    if(!db.commit()){
        const StorageError commitErr = classifySqlError(db.lastError(), QStringLiteral("提交数据库迁移失败"));
        db.rollback();
        return commitErr;
    }

    return {};
}

StorageError TaskRepository::loadAllTasks(QList<TaskItem>* outTasks) const{
    //没有待办
    if(outTasks == nullptr){
        return {TaskErrorCode::InvalidInput, QStringLiteral("输出任务列表指针为空")};
    }

    //数据库没打开
    if(!isOpen_){
        return {TaskErrorCode::StorageError, QStringLiteral("任务数据库尚未打开")};
    }

    //借出连接并创建查询器
    QSqlDatabase db = QSqlDatabase::database(connectionName_, false);
    QSqlQuery query(db);

    //执行SELECT查询
    if(!query.exec(QStringLiteral("SELECT id, created_utc_ms, title, done, due_utc_ms, ack_utc_ms "
                                   "FROM tasks "
                                   "ORDER BY created_utc_ms ASC, id ASC"))){
        return classifySqlError(query.lastError(), QStringLiteral("读取待办列表失败"));
    }

    //逐行装进列表并交还结果
    QList<TaskItem> items; //临时列表
    while(query.next()){
        items.append(readTaskFromQuery(query));
    }
    query.finish();
    *outTasks = items;
    return {};
}

StorageError TaskRepository::findTaskById(const QString& id, std::optional<TaskItem>* outTask) const{
    if(outTask == nullptr){
        return {TaskErrorCode::InvalidInput, QStringLiteral("输出任务指针为空")};
    }

    if(!isOpen_){
        return {TaskErrorCode::StorageError, QStringLiteral("任务数据库尚未打开")};
    }

    //借出连接并创建查询器
    QSqlDatabase db = QSqlDatabase::database(connectionName_, false);
    QSqlQuery query(db);

    //按ID查询
    query.prepare(QStringLiteral("SELECT id, created_utc_ms, title, done, due_utc_ms, ack_utc_ms "
                  "FROM tasks "
                  "WHERE id = :id"));
    query.bindValue(QStringLiteral(":id"),id);
    if(!query.exec()){
        return classifySqlError(query.lastError(), QStringLiteral("查询待办任务失败"));
    }

    //取单行结果并收尾
    if(query.next()){
        *outTask = readTaskFromQuery(query);
    }
    else{
        *outTask = std::nullopt;
    }

    query.finish();
    return {};
}

StorageError TaskRepository::insertTask(const TaskItem& task){
    if(!isOpen_){
        return {TaskErrorCode::StorageError, QStringLiteral("任务数据库尚未打开")};
    }

    //借出连接并开启事务
    QSqlDatabase db = QSqlDatabase::database(connectionName_, false);
    if(!db.transaction()){
        return classifySqlError(db.lastError(), QStringLiteral("无法开启新增待办事务"));
    }

    StorageError writeErr;
    //参数化insert
    {
        QSqlQuery query(db);
        query.prepare(QStringLiteral("INSERT INTO tasks (id, created_utc_ms, title, done, due_utc_ms, ack_utc_ms) "
                      "VALUES (:id, :created_utc_ms, :title, :done, :due_utc_ms, :ack_utc_ms)"));

        query.bindValue(QStringLiteral(":id"),task.id);
        query.bindValue(QStringLiteral(":created_utc_ms"),task.createdUtcMs);
        query.bindValue(QStringLiteral(":title"),task.title);
        query.bindValue(QStringLiteral(":done"),task.done ? 1 : 0);
        query.bindValue(QStringLiteral(":due_utc_ms"),optionalInt64ToVariant(task.dueUtcMs));
        query.bindValue(QStringLiteral(":ack_utc_ms"),optionalInt64ToVariant(task.ackUtcMs));

        if(!query.exec()){
            writeErr = classifySqlError(query.lastError(), QStringLiteral("新增待办失败"));
        }
        query.finish();
    }

    if(!writeErr.ok()){
        db.rollback();
        return writeErr;
    }

    if(!db.commit()){
        const StorageError commitErr = classifySqlError(db.lastError(), QStringLiteral("提交新增待办失败"));
        db.rollback();
        return commitErr;
    }
    return {};
}

StorageError TaskRepository::updateTask(const TaskItem& task){
    if(!isOpen_){
        return {TaskErrorCode::StorageError, QStringLiteral("任务数据库尚未打开")};
    }

    //借出连接并开启事务
    QSqlDatabase db = QSqlDatabase::database(connectionName_, false);
    if(!db.transaction()){
        return classifySqlError(db.lastError(), QStringLiteral("无法开启更新待办事务"));
    }

    StorageError writeErr;
    //参数化update
    {
        QSqlQuery query(db);
        query.prepare("UPDATE tasks "
                      "SET title = :title, done = :done, due_utc_ms = :due_utc_ms, ack_utc_ms = "
                      ":ack_utc_ms "
                      "WHERE id = :id");

        query.bindValue(QStringLiteral(":id"),task.id);
        query.bindValue(QStringLiteral(":title"),task.title);
        query.bindValue(QStringLiteral(":done"),task.done ? 1 : 0);
        query.bindValue(QStringLiteral(":due_utc_ms"),optionalInt64ToVariant(task.dueUtcMs));
        query.bindValue(QStringLiteral(":ack_utc_ms"),optionalInt64ToVariant(task.ackUtcMs));

        if(!query.exec()){
            writeErr = classifySqlError(query.lastError(), QStringLiteral("更新待办失败"));
        }
        else if(query.numRowsAffected() <= 0){
            writeErr = StorageError{TaskErrorCode::NotFound, QStringLiteral("未找到目标待办任务")};
        }
        query.finish();
    }

    if(!writeErr.ok()){
        db.rollback();
        return writeErr;
    }

    if(!db.commit()){
        const StorageError commitErr = classifySqlError(db.lastError(), QStringLiteral("提交更新待办失败"));
        db.rollback();
        return commitErr;
    }
    return {};
}

StorageError TaskRepository::removeTask(const QString& id){
    if(!isOpen_){
        return {TaskErrorCode::StorageError, QStringLiteral("任务数据库尚未打开")};
    }

    //借出连接并开启事务
    QSqlDatabase db = QSqlDatabase::database(connectionName_, false);
    if(!db.transaction()){
        return classifySqlError(db.lastError(), QStringLiteral("无法开启删除待办事务"));
    }

    StorageError writeErr;
    //参数化delete
    {
        QSqlQuery query(db);
        query.prepare(QStringLiteral("DELETE FROM tasks WHERE id = :id"));

        query.bindValue(QStringLiteral(":id"),id);


        if(!query.exec()){
            writeErr = classifySqlError(query.lastError(), QStringLiteral("删除待办失败"));
        }
        else if(query.numRowsAffected() <= 0){
            writeErr = StorageError{TaskErrorCode::NotFound, QStringLiteral("未找到目标待办任务")};
        }
        query.finish();
    }

    if(!writeErr.ok()){
        db.rollback();
        return writeErr;
    }

    if(!db.commit()){
        const StorageError commitErr = classifySqlError(db.lastError(), QStringLiteral("提交删除待办失败"));
        db.rollback();
        return commitErr;
    }
    return {};
}






















