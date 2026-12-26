#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "storage/taskrepository.h"
#include "tasks/taskservice.h"

namespace {

bool execRawSqlOnFile(const QString& dbPath, const QStringList& statements)
{
    const QString connName = QStringLiteral("test_raw_") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool allOk = true;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(dbPath);
        if (!db.open()) {
            allOk = false;
        } else {
            QSqlQuery query(db);
            for (const QString& sql : statements) {
                if (!query.exec(sql)) {
                    allOk = false;
                    break;
                }
            }
            query.finish();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connName);
    return allOk;
}

int readUserVersionFromFile(const QString& dbPath)
{
    const QString connName = QStringLiteral("test_ver_") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    int version = -1;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(dbPath);
        if (db.open()) {
            QSqlQuery query(db);
            if (query.exec(QStringLiteral("PRAGMA user_version")) && query.next()) {
                version = query.value(0).toInt();
            }
            query.finish();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connName);
    return version;
}

bool hasIndexInFile(const QString& dbPath, const QString& indexName)
{
    const QString connName = QStringLiteral("test_idx_") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool found = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(dbPath);
        if (db.open()) {
            QSqlQuery query(db);
            query.prepare(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'index' AND name = :name"));
            query.bindValue(QStringLiteral(":name"), indexName);
            if (query.exec() && query.next()) {
                found = true;
            }
            query.finish();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connName);
    return found;
}

} // namespace

class TestTasks : public QObject
{
    Q_OBJECT

private slots:
    // 1. 临时内存库测 CRUD、稳定排序与 NotFound 事务安全回滚
    void memoryDatabaseCrudAndStableOrdering()
    {
        TaskRepository repo(QStringLiteral(":memory:"));
        TaskService service(repo);

        QSignalSpy loadedSpy(&service, &TaskService::tasksLoaded);
        QSignalSpy insertedSpy(&service, &TaskService::taskInserted);
        QSignalSpy updatedSpy(&service, &TaskService::taskUpdated);
        QSignalSpy removedSpy(&service, &TaskService::taskRemoved);

        QVERIFY(service.initialize(1000).ok());
        QCOMPARE(loadedSpy.count(), 1);
        QCOMPARE(service.tasks().size(), 0);

        TaskItem first;
        TaskItem second;
        QVERIFY(service.createTask(QStringLiteral("  写实验报告  "), 5000, &first, 1000).ok());
        QVERIFY(service.createTask(QStringLiteral("复习操作系统"), std::nullopt, &second, 2000).ok());

        QCOMPARE(first.title, QStringLiteral("写实验报告"));
        QCOMPARE(insertedSpy.count(), 2);
        QCOMPARE(service.tasks().size(), 2);
        QCOMPARE(service.tasks().at(0).id, first.id);
        QCOMPARE(service.tasks().at(1).id, second.id);

        // 改标题与改期不应改变按 (created_utc_ms, id) 的稳定行顺序
        QVERIFY(service.editTask(first.id, QStringLiteral("写完实验报告并提交"), 9000, 3000).ok());
        QCOMPARE(updatedSpy.count(), 1);
        QCOMPARE(service.tasks().at(0).id, first.id);
        QCOMPARE(service.tasks().at(0).title, QStringLiteral("写完实验报告并提交"));
        QCOMPARE(service.tasks().at(0).dueUtcMs.value(), qint64(9000));

        // 查不存在 ID 的更新与删除返回 NotFound，且不能留下悬挂事务影响后续写入
        TaskItem missing;
        missing.id = QStringLiteral("non-existent-id");
        missing.title = QStringLiteral("不存在");
        QCOMPARE(repo.updateTask(missing).code, TaskErrorCode::NotFound);
        QCOMPARE(repo.removeTask(QStringLiteral("non-existent-id")).code, TaskErrorCode::NotFound);

        // 紧接着再删除与新建必须照常成功（验证事务已正确回滚）
        QVERIFY(service.removeTask(second.id).ok());
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(service.tasks().size(), 1);

        TaskItem third;
        QVERIFY(service.createTask(QStringLiteral("事务健康验证"), std::nullopt, &third, 4000).ok());
        QCOMPARE(service.tasks().size(), 2);
    }

    // 2. 标题校验：拒绝空串、全空白、内嵌 NUL、超过 200 Unicode 码点；允许恰好 200 个 Emoji
    void titleValidationHandlesUnicodeAndNul()
    {
        TaskRepository repo(QStringLiteral(":memory:"));
        TaskService service(repo);
        QVERIFY(service.initialize(1000).ok());

        QSignalSpy insertedSpy(&service, &TaskService::taskInserted);

        QCOMPARE(service.createTask(QStringLiteral(""), std::nullopt, nullptr, 1000).code, TaskErrorCode::InvalidInput);
        QCOMPARE(service.createTask(QStringLiteral("   \t\n  "), std::nullopt, nullptr, 1000).code, TaskErrorCode::InvalidInput);

        QString withNul = QStringLiteral("正常标题");
        withNul.append(QChar(u'\0'));
        withNul.append(QStringLiteral("尾巴"));
        QCOMPARE(service.createTask(withNul, std::nullopt, nullptr, 1000).code, TaskErrorCode::InvalidInput);

        // 单个猫猫 Emoji (U+1F431) 在 UTF-16 占 2 码元，但 Unicode 码点为 1
        const QString catEmoji = QString::fromUtf8("\xF0\x9F\x90\xB1");
        QString exact200;
        for (int i = 0; i < 200; ++i) {
            exact200.append(catEmoji);
        }
        QString over201 = exact200 + catEmoji;

        QCOMPARE(service.createTask(over201, std::nullopt, nullptr, 1000).code, TaskErrorCode::InvalidInput);
        QCOMPARE(insertedSpy.count(), 0);

        TaskItem created;
        QVERIFY(service.createTask(QStringLiteral(" ") + exact200 + QStringLiteral(" "), std::nullopt, &created, 1000).ok());
        QCOMPARE(created.title, exact200);
        QCOMPARE(insertedSpy.count(), 1);
    }

    // 3. 临时目录文件库重开：验证新建、改期、完成与确认提醒跨重启持久化
    void fileDatabaseReopenPersistsTasksAndAck()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString dbPath = tempDir.filePath(QStringLiteral("tasks.db"));

        QString id1;
        QString id2;
        {
            TaskRepository repo(dbPath);
            TaskService service(repo);
            QVERIFY(service.initialize(1000).ok());

            TaskItem t1;
            TaskItem t2;
            QVERIFY(service.createTask(QStringLiteral("交作业"), 2000, &t1, 1000).ok());
            QVERIFY(service.createTask(QStringLiteral("买牛奶"), 3000, &t2, 1100).ok());
            id1 = t1.id;
            id2 = t2.id;

            // 改期一项并确认，完成另一项
            QVERIFY(service.editTask(id1, QStringLiteral("交架构作业"), 2500, 1200).ok());
            QVERIFY(service.acknowledgeReminder(id1, 2500, 2600).ok());
            QVERIFY(service.setTaskCompleted(id2, true, 2700).ok());
        }

        // 重启后重新打开并核对
        {
            TaskRepository repo(dbPath);
            TaskService service(repo);
            QSignalSpy overdueSpy(&service, &TaskService::overdueSummaryReady);
            QVERIFY(service.initialize(5000).ok());

            QCOMPARE(service.tasks().size(), 2);
            QCOMPARE(service.tasks().at(0).id, id1);
            QCOMPARE(service.tasks().at(0).title, QStringLiteral("交架构作业"));
            QCOMPARE(service.tasks().at(0).dueUtcMs.value(), qint64(2500));
            QVERIFY(service.tasks().at(0).isAcknowledged());
            QCOMPARE(service.tasks().at(0).ackUtcMs.value(), qint64(2600));

            QCOMPARE(service.tasks().at(1).id, id2);
            QVERIFY(service.tasks().at(1).done);

            // 已确认项与已完成项重启后都不再进入逾期汇总或待确认列表
            QCOMPARE(overdueSpy.count(), 0);
            QVERIFY(service.pendingDueTasks(5000).isEmpty());
        }
    }

    // 4. 迁移测试：v1 旧库先生成通过 quick_check 的一致备份再升至 v2；坏旧库迁移失败则回滚保护原库
    void migrationCreatesVerifiedBackupAndHandlesFailure()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 4A. 健康 v1 旧库（有表无索引，user_version = 1）
        const QString oldDbPath = tempDir.filePath(QStringLiteral("legacy_v1.db"));
        QVERIFY(execRawSqlOnFile(oldDbPath, {
            QStringLiteral(
                "CREATE TABLE tasks ("
                "id TEXT PRIMARY KEY NOT NULL, "
                "created_utc_ms INTEGER NOT NULL, "
                "title TEXT NOT NULL CHECK(length(title) >= 1 AND length(title) <= 200), "
                "done INTEGER NOT NULL CHECK(done IN (0, 1)), "
                "due_utc_ms INTEGER, "
                "ack_utc_ms INTEGER)"),
            QStringLiteral("INSERT INTO tasks VALUES ('old-1', 1000, '旧版待办', 0, 5000, NULL)"),
            QStringLiteral("PRAGMA user_version = 1")
        }));
        QVERIFY(!hasIndexInFile(oldDbPath, QStringLiteral("idx_tasks_done_due")));

        {
            TaskRepository repo(oldDbPath);
            QVERIFY(repo.open().ok());

            QList<TaskItem> loaded;
            QVERIFY(repo.loadAllTasks(&loaded).ok());
            QCOMPARE(loaded.size(), 1);
            QCOMPARE(loaded.at(0).id, QStringLiteral("old-1"));
            QCOMPARE(loaded.at(0).title, QStringLiteral("旧版待办"));
        }

        // 升级完成后 user_version 应为 2、索引已创建、同目录应存在 .bak-v1- 备份文件
        QCOMPARE(readUserVersionFromFile(oldDbPath), TaskRepository::kCurrentSchemaVersion);
        QVERIFY(hasIndexInFile(oldDbPath, QStringLiteral("idx_tasks_done_due")));
        const QStringList backups = QDir(tempDir.path()).entryList(
            {QStringLiteral("legacy_v1.db.bak-v1-*")}, QDir::Files);
        QCOMPARE(backups.size(), 1);

        // 4B. 坏 v1 旧库（user_version = 1 但缺少 tasks 表，导致 v1->v2 建索引失败）
        const QString brokenDbPath = tempDir.filePath(QStringLiteral("broken_v1.db"));
        QVERIFY(execRawSqlOnFile(brokenDbPath, {
            QStringLiteral("CREATE TABLE other_table (x INTEGER)"),
            QStringLiteral("PRAGMA user_version = 1")
        }));

        {
            TaskRepository repo(brokenDbPath);
            const StorageError err = repo.open();
            QVERIFY(!err.ok());
            QVERIFY(!repo.isOpen());
        }
        // 迁移失败必须回滚并保留旧版本号
        QCOMPARE(readUserVersionFromFile(brokenDbPath), 1);
    }

    // 5. 高版本库拒写（SchemaTooNew）与只读库写入失败保留原模型
    void rejectsSchemaTooNewAndReadOnlyFile()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 5A. 未来高版本库 user_version = 99
        const QString futureDbPath = tempDir.filePath(QStringLiteral("future_v99.db"));
        QVERIFY(execRawSqlOnFile(futureDbPath, {
            QStringLiteral("PRAGMA user_version = 99")
        }));
        {
            TaskRepository repo(futureDbPath);
            const StorageError err = repo.open();
            QCOMPARE(err.code, TaskErrorCode::SchemaTooNew);
            QVERIFY(!repo.isOpen());
        }

        // 5B. 只读数据库文件：初始化读取成功，写入失败且不改内存、不发成功信号
        const QString roDbPath = tempDir.filePath(QStringLiteral("readonly.db"));
        QString existingId;
        {
            TaskRepository repo(roDbPath);
            TaskService service(repo);
            QVERIFY(service.initialize(1000).ok());
            TaskItem item;
            QVERIFY(service.createTask(QStringLiteral("只读前旧标题"), std::nullopt, &item, 1000).ok());
            existingId = item.id;
        }

        const QFileDevice::Permissions origPerms = QFile::permissions(roDbPath);
        QVERIFY(QFile::setPermissions(
            roDbPath, origPerms & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser | QFileDevice::WriteGroup | QFileDevice::WriteOther)));

        {
            TaskRepository repo(roDbPath);
            TaskService service(repo);
            QVERIFY(service.initialize(2000).ok());

            QSignalSpy updatedSpy(&service, &TaskService::taskUpdated);
            QSignalSpy insertedSpy(&service, &TaskService::taskInserted);

            const StorageError editErr = service.editTask(existingId, QStringLiteral("试图改写"), std::nullopt, 2100);
            QVERIFY(!editErr.ok());
            QCOMPARE(updatedSpy.count(), 0);
            QCOMPARE(service.tasks().at(0).title, QStringLiteral("只读前旧标题"));

            const StorageError createErr = service.createTask(QStringLiteral("试图新增"), std::nullopt, nullptr, 2200);
            QVERIFY(!createErr.ok());
            QCOMPARE(insertedSpy.count(), 0);
            QCOMPARE(service.tasks().size(), 1);
        }

        // 恢复写权限以便 QTemporaryDir 顺利清理
        QFile::setPermissions(roDbPath, origPerms);
    }

    // 6. 锁冲突测试（架构文档核心用例）：两连接在回滚日志模式下令读事务持锁，写事务提交遇忙回滚、旧值保留、成功信号为 0
    void lockConflictRollsBackAndEmitsZeroSuccessSignals()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString dbPath = tempDir.filePath(QStringLiteral("lock_test.db"));

        // 使用短锁等待上限（80ms）快速确定性复现锁忙
        TaskRepository repo(dbPath, 80);
        TaskService service(repo);
        QVERIFY(service.initialize(1000).ok());

        TaskItem created;
        QVERIFY(service.createTask(QStringLiteral("原值标题"), 5000, &created, 1000).ok());

        // 开启第二条独立连接，在回滚日志模式下启动读事务持有共享读锁
        const QString holderConnName = QStringLiteral("lock_holder_") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        {
            QSqlDatabase holderDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), holderConnName);
            holderDb.setDatabaseName(dbPath);
            QVERIFY(holderDb.open());
            {
                QSqlQuery lockQuery(holderDb);
                QVERIFY(lockQuery.exec(QStringLiteral("PRAGMA journal_mode = DELETE")));
                QVERIFY(lockQuery.exec(QStringLiteral("BEGIN TRANSACTION")));
                QVERIFY(lockQuery.exec(QStringLiteral("SELECT id FROM tasks")));
                QVERIFY(lockQuery.next());

                QSignalSpy updatedSpy(&service, &TaskService::taskUpdated);
                QSignalSpy insertedSpy(&service, &TaskService::taskInserted);
                QSignalSpy removedSpy(&service, &TaskService::taskRemoved);

                // 写事务在提交升级 EXCLUSIVE 锁时应遇忙回滚
                const StorageError editErr = service.editTask(created.id, QStringLiteral("锁冲突新标题"), 9000, 2000);
                QCOMPARE(editErr.code, TaskErrorCode::DatabaseLocked);
                QCOMPARE(updatedSpy.count(), 0);
                QCOMPARE(insertedSpy.count(), 0);
                QCOMPARE(removedSpy.count(), 0);
                QCOMPARE(service.tasks().at(0).title, QStringLiteral("原值标题"));
                QCOMPARE(service.tasks().at(0).dueUtcMs.value(), qint64(5000));

                lockQuery.finish();
                QVERIFY(lockQuery.exec(QStringLiteral("COMMIT")));
            }
            holderDb.close();
        }
        QSqlDatabase::removeDatabase(holderConnName);

        // 核对磁盘仍保留旧值
        std::optional<TaskItem> onDisk;
        QVERIFY(repo.findTaskById(created.id, &onDisk).ok());
        QVERIFY(onDisk.has_value());
        QCOMPARE(onDisk->title, QStringLiteral("原值标题"));

        // 锁释放后重试应立刻成功
        QVERIFY(service.editTask(created.id, QStringLiteral("重试后新标题"), 9000, 3000).ok());
        QCOMPARE(service.tasks().at(0).title, QStringLiteral("重试后新标题"));
    }

    // 7. 提醒去重、改期清去重与确认、迟到旧确认防误清（StaleAck）及定时器按需启停
    void reminderDeduplicationRescheduleAndStaleAck()
    {
        TaskRepository repo(QStringLiteral(":memory:"));
        TaskService service(repo);
        QVERIFY(service.initialize(1000).ok());
        QVERIFY(!service.isReminderTimerActive());

        QSignalSpy dueSpy(&service, &TaskService::reminderDue);

        // 普通待办不启动定时器
        TaskItem plainTask;
        QVERIFY(service.createTask(QStringLiteral("无提醒待办"), std::nullopt, &plainTask, 1000).ok());
        QVERIFY(!service.isReminderTimerActive());

        // 带未来提醒的待办启动定时器（创建时间晚 1ms，确保稳定排在 plainTask 之后）
        TaskItem timedTask;
        QVERIFY(service.createTask(QStringLiteral("喝水提醒"), 5000, &timedTask, 1001).ok());
        QVERIFY(service.isReminderTimerActive());

        // 未到点不触发
        QVERIFY(service.checkDueReminders(4999).isEmpty());
        QCOMPARE(dueSpy.count(), 0);

        // 到点触发一次，连续重复检查不再重复触发（一次驻留去重），且停表省电
        QCOMPARE(service.checkDueReminders(5000).size(), 1);
        QCOMPARE(dueSpy.count(), 1);
        QVERIFY(service.checkDueReminders(5000).isEmpty());
        QVERIFY(service.checkDueReminders(6000).isEmpty());
        QCOMPARE(dueSpy.count(), 1);
        QVERIFY(!service.isReminderTimerActive());

        // 改期到 8000：清除旧去重与确认状态，并重新启动定时器
        QVERIFY(service.editTask(timedTask.id, QStringLiteral("喝水提醒"), 8000, 6100).ok());
        QVERIFY(service.isReminderTimerActive());

        // 迟到的旧确认（携带旧时刻 5000）必须被拒绝返回 StaleAck，不能误确认新提醒 8000
        QCOMPARE(service.acknowledgeReminder(timedTask.id, 5000, 6200).code, TaskErrorCode::StaleAck);
        QVERIFY(!service.tasks().at(1).isAcknowledged());

        // 到达新时刻 8000 再次触发一次提醒
        QCOMPARE(service.checkDueReminders(8000).size(), 1);
        QCOMPARE(dueSpy.count(), 2);

        // 携带正确的当前时刻 8000 才确认成功，此后从待确认列表移除
        QVERIFY(service.acknowledgeReminder(timedTask.id, 8000, 8100).ok());
        QVERIFY(service.tasks().at(1).isAcknowledged());
        QVERIFY(service.pendingDueTasks(9000).isEmpty());
        QVERIFY(!service.isReminderTimerActive());
    }

    // 8. 启动逾期汇总与驻留去重：开机汇总后不立即重复弹单条提醒，确认后重启不再汇总
    void startupOverdueSummaryAndNoImmediateDuplicate()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString dbPath = tempDir.filePath(QStringLiteral("overdue.db"));

        QString dueId;
        {
            TaskRepository repo(dbPath);
            TaskService service(repo);
            QVERIFY(service.initialize(1000).ok());
            TaskItem item;
            QVERIFY(service.createTask(QStringLiteral("离线错过的提醒"), 2000, &item, 1000).ok());
            dueId = item.id;
        }

        // 模拟离线至时刻 9000 后重新启动
        {
            TaskRepository repo(dbPath);
            TaskService service(repo);
            QSignalSpy overdueSpy(&service, &TaskService::overdueSummaryReady);
            QSignalSpy dueSpy(&service, &TaskService::reminderDue);

            QVERIFY(service.initialize(9000).ok());
            QCOMPARE(overdueSpy.count(), 1);
            QCOMPARE(overdueSpy.at(0).at(0).value<QList<TaskItem>>().size(), 1);

            // 紧接着定时检查不能立刻再把同一条逾期重复播报一遍
            QVERIFY(service.checkDueReminders(9500).isEmpty());
            QCOMPARE(dueSpy.count(), 0);
            // 但待确认列表始终包含它直到用户确认
            QCOMPARE(service.pendingDueTasks(9500).size(), 1);

            QVERIFY(service.acknowledgeReminder(dueId, 2000, 9600).ok());
            QVERIFY(service.pendingDueTasks(9700).isEmpty());
        }
    }
};

QTEST_GUILESS_MAIN(TestTasks)
#include "test_tasks.moc"
