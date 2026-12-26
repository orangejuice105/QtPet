#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

#include "storage/taskrepository.h"
#include "tasks/taskservice.h"
#include "ui/tasklistmodel.h"

class TestTaskListModel : public QObject
{
    Q_OBJECT

private slots:
    // 1. 附加 QAbstractItemModelTester 与 QSignalSpy，全面验证加载、插入、编辑、删除、去重与重载
    void modelTesterAndExactRolesAcrossLifecycle()
    {
        TaskRepository repo(QStringLiteral(":memory:"));
        TaskService service(repo);
        TaskListModel model;

        // 挂载 Qt 官方模型契约测试器（任何行列/信号违约都会直接报错）
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

        connect(&service, &TaskService::tasksLoaded, &model, &TaskListModel::setTasks);
        connect(&service, &TaskService::taskInserted, &model, &TaskListModel::onTaskInserted);
        connect(&service, &TaskService::taskUpdated, &model, &TaskListModel::onTaskUpdated);
        connect(&service, &TaskService::taskRemoved, &model, &TaskListModel::onTaskRemoved);

        QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
        QSignalSpy insertedSpy(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removedSpy(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy dataChangedSpy(&model, &QAbstractItemModel::dataChanged);

        // 初始化加载空列表
        QVERIFY(service.initialize(1000).ok());
        QCOMPARE(resetSpy.count(), 1);
        QCOMPARE(model.rowCount(), 0);

        // 乱序创建 3 条（时间 3000 -> 1000 -> 2000），验证按 (createdUtcMs, id) 精准插入对应行
        TaskItem t3;
        TaskItem t1;
        TaskItem t2;
        QVERIFY(service.createTask(QStringLiteral("第三条"), std::nullopt, &t3, 3000).ok());
        QCOMPARE(insertedSpy.count(), 1);
        QCOMPARE(insertedSpy.at(0).at(1).toInt(), 0);
        QCOMPARE(insertedSpy.at(0).at(2).toInt(), 0);

        QVERIFY(service.createTask(QStringLiteral("第一条"), 5000, &t1, 1000).ok());
        QCOMPARE(insertedSpy.count(), 2);
        QCOMPARE(insertedSpy.at(1).at(1).toInt(), 0); // 早于 3000，应插在第 0 行
        QCOMPARE(insertedSpy.at(1).at(2).toInt(), 0);

        QVERIFY(service.createTask(QStringLiteral("第二条"), std::nullopt, &t2, 2000).ok());
        QCOMPARE(insertedSpy.count(), 3);
        QCOMPARE(insertedSpy.at(2).at(1).toInt(), 1); // 介于 1000 与 3000 之间，应插在第 1 行
        QCOMPARE(insertedSpy.at(2).at(2).toInt(), 1);

        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.rowCount(model.index(0, 0)), 0); // 平铺列表任何行下均无子行
        QCOMPARE(model.rowOfId(t1.id), 0);
        QCOMPARE(model.rowOfId(t2.id), 1);
        QCOMPARE(model.rowOfId(t3.id), 2);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::IdRole).toString(), t1.id);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::TitleRole).toString(), QStringLiteral("第一条"));
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::DoneRole).toBool(), false);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::HasDueRole).toBool(), true);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::DueUtcMsRole).toLongLong(), qint64(5000));
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::IsAcknowledgedRole).toBool(), false);

        // 验证第 0 行重复触发 onTaskInserted 走更新而不是重复插行
        TaskItem dupFirst = t1;
        dupFirst.title = QStringLiteral("第一条重复插入防重");
        model.onTaskInserted(dupFirst);
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(insertedSpy.count(), 3);

        // 恢复同步：通过正式 service 仅修改第 0 行标题 -> dataChanged 角色必须精确含 TitleRole 与 DisplayRole，不含 DoneRole/DueUtcMsRole
        dataChangedSpy.clear();
        QVERIFY(service.editTask(t1.id, QStringLiteral("第一条改标题"), 5000, 4000).ok());
        QCOMPARE(dataChangedSpy.count(), 1);
        QCOMPARE(dataChangedSpy.at(0).at(0).toModelIndex().row(), 0);
        const QList<int> titleRoles = dataChangedSpy.at(0).at(2).value<QList<int>>();
        QVERIFY(titleRoles.contains(TaskListModel::TitleRole));
        QVERIFY(titleRoles.contains(Qt::DisplayRole));
        QVERIFY(!titleRoles.contains(TaskListModel::DoneRole));
        QVERIFY(!titleRoles.contains(TaskListModel::DueUtcMsRole));
        QCOMPARE(model.rowOfId(t1.id), 0); // 稳定排序不因改标题移动

        // 仅切换完成状态 -> 角色精确含 DoneRole 与 DisplayRole，不含 TitleRole
        dataChangedSpy.clear();
        QVERIFY(service.setTaskCompleted(t2.id, true, 4100).ok());
        QCOMPARE(dataChangedSpy.count(), 1);
        QCOMPARE(dataChangedSpy.at(0).at(0).toModelIndex().row(), 1);
        const QList<int> doneRoles = dataChangedSpy.at(0).at(2).value<QList<int>>();
        QVERIFY(doneRoles.contains(TaskListModel::DoneRole));
        QVERIFY(doneRoles.contains(Qt::DisplayRole));
        QVERIFY(!doneRoles.contains(TaskListModel::TitleRole));
        QCOMPARE(model.data(model.index(1, 0), TaskListModel::DoneRole).toBool(), true);

        // 确认第 0 行提醒 -> 角色精确含 IsAcknowledgedRole、AckUtcMsRole 与 DisplayRole
        dataChangedSpy.clear();
        QVERIFY(service.acknowledgeReminder(t1.id, 5000, 5100).ok());
        QCOMPARE(dataChangedSpy.count(), 1);
        const QList<int> ackRoles = dataChangedSpy.at(0).at(2).value<QList<int>>();
        QVERIFY(ackRoles.contains(TaskListModel::IsAcknowledgedRole));
        QVERIFY(ackRoles.contains(TaskListModel::AckUtcMsRole));
        QVERIFY(ackRoles.contains(Qt::DisplayRole));
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::IsAcknowledgedRole).toBool(), true);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::AckUtcMsRole).toLongLong(), qint64(5100));

        // 删除中间第 1 行 -> rowsRemoved 起止行号为 (1, 1)，剩余 ID 对应准确
        QVERIFY(service.removeTask(t2.id).ok());
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(removedSpy.at(0).at(1).toInt(), 1);
        QCOMPARE(removedSpy.at(0).at(2).toInt(), 1);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.rowOfId(t1.id), 0);
        QCOMPARE(model.rowOfId(t3.id), 1);
        QCOMPARE(model.rowOfId(t2.id), -1);

        // 重载快照 -> 触发 modelReset 且行数与 ID 保持一致
        QVERIFY(service.initialize(6000).ok());
        QCOMPARE(resetSpy.count(), 2);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::IdRole).toString(), t1.id);
        QCOMPARE(model.data(model.index(1, 0), TaskListModel::IdRole).toString(), t3.id);
    }

    // 2. 写失败（校验失败 & 锁冲突提交失败）不能改变模型内容，也不应产生成功变更信号
    void failedWriteDoesNotMutateModel()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString dbPath = tempDir.filePath(QStringLiteral("model_lock.db"));

        TaskRepository repo(dbPath, 80);
        TaskService service(repo);
        TaskListModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

        connect(&service, &TaskService::tasksLoaded, &model, &TaskListModel::setTasks);
        connect(&service, &TaskService::taskInserted, &model, &TaskListModel::onTaskInserted);
        connect(&service, &TaskService::taskUpdated, &model, &TaskListModel::onTaskUpdated);
        connect(&service, &TaskService::taskRemoved, &model, &TaskListModel::onTaskRemoved);

        QVERIFY(service.initialize(1000).ok());
        TaskItem original;
        QVERIFY(service.createTask(QStringLiteral("原始任务"), 5000, &original, 1000).ok());
        QCOMPARE(model.rowCount(), 1);

        QSignalSpy insertedSpy(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removedSpy(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy dataChangedSpy(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);

        // 2A. 业务校验失败（空标题）
        QCOMPARE(service.createTask(QStringLiteral("   "), std::nullopt, nullptr, 1500).code, TaskErrorCode::InvalidInput);
        QCOMPARE(service.editTask(original.id, QStringLiteral(""), 6000, 1500).code, TaskErrorCode::InvalidInput);
        QCOMPARE(insertedSpy.count(), 0);
        QCOMPARE(dataChangedSpy.count(), 0);
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.data(model.index(0, 0), TaskListModel::TitleRole).toString(), QStringLiteral("原始任务"));

        // 2B. 外部读事务持锁导致数据库提交失败 -> 模型必须原封不动，所有信号计数为 0
        const QString holderConnName = QStringLiteral("model_lock_holder_") + QUuid::createUuid().toString(QUuid::WithoutBraces);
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

                QCOMPARE(service.editTask(original.id, QStringLiteral("失败的新标题"), 9000, 2000).code,
                         TaskErrorCode::DatabaseLocked);
                QCOMPARE(service.removeTask(original.id).code, TaskErrorCode::DatabaseLocked);

                QCOMPARE(insertedSpy.count(), 0);
                QCOMPARE(removedSpy.count(), 0);
                QCOMPARE(dataChangedSpy.count(), 0);
                QCOMPARE(resetSpy.count(), 0);
                QCOMPARE(model.rowCount(), 1);
                QCOMPARE(model.data(model.index(0, 0), TaskListModel::TitleRole).toString(), QStringLiteral("原始任务"));
                QCOMPARE(model.data(model.index(0, 0), TaskListModel::DueUtcMsRole).toLongLong(), qint64(5000));

                lockQuery.finish();
                QVERIFY(lockQuery.exec(QStringLiteral("COMMIT")));
            }
            holderDb.close();
        }
        QSqlDatabase::removeDatabase(holderConnName);
    }
};

QTEST_GUILESS_MAIN(TestTaskListModel)
#include "test_tasklistmodel.moc"
