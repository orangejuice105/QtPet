#include <QSignalSpy>
#include <QtTest>
#include "pet/petcontroller.h"

class TestPetController : public QObject
{
    Q_OBJECT

private slots:
    // 测试核心反例：行走 A 被按住打断，松手后开始行走 B，此时迟到的 A 完成回调不能误停 B
    void staleWalkACallbackDoesNotCancelWalkB()
    {
        PetController controller;
        QSignalSpy stateSpy(&controller, &PetController::stateChanged);
        QSignalSpy startWalkSpy(&controller, &PetController::startWalk);
        QSignalSpy stopWalkSpy(&controller, &PetController::stopWalk);

        const QRect workArea(0, 0, 1000, 800);
        const QSize windowSize(180, 180);

        // 1. 启动向右行走 A
        QVERIFY(controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 120));
        const quint64 walkIdA = controller.activeWalkId();
        QVERIFY(walkIdA != 0);
        QCOMPARE(controller.state(), PetState::Walking);
        QCOMPARE(startWalkSpy.count(), 1);
        QCOMPARE(startWalkSpy.at(0).at(0).value<quint64>(), walkIdA);
        QCOMPARE(startWalkSpy.at(0).at(1).toPoint(), QPoint(420, 300));
        QCOMPARE(startWalkSpy.at(0).at(3).toBool(), false); // 向右走不镜像

        // 2. 鼠标按下打断行走 A -> 立刻作废 walkIdA 并发出 stopWalk
        controller.onPressed();
        QCOMPARE(controller.state(), PetState::Held);
        QCOMPARE(controller.activeWalkId(), quint64(0));
        QCOMPARE(stopWalkSpy.count(), 1);

        // 3. 松手回 Idle，随即启动向左行走 B
        controller.onReleased();
        QCOMPARE(controller.state(), PetState::Idle);

        QVERIFY(controller.tryStartWalk(QPoint(420, 300), windowSize, workArea, -120));
        const quint64 walkIdB = controller.activeWalkId();
        QVERIFY(walkIdB != 0);
        QVERIFY(walkIdB != walkIdA);
        QCOMPARE(controller.state(), PetState::Walking);
        QCOMPARE(startWalkSpy.count(), 2);
        QCOMPARE(startWalkSpy.at(1).at(3).toBool(), true); // 向左走需水平翻转

        // 4. 关键验证：投递 A 的迟到完成回调 -> 必须被丢弃，B 毫发无损
        const int stateCountBeforeStale = stateSpy.count();
        controller.onWalkFinished(walkIdA);
        QCOMPARE(controller.state(), PetState::Walking);
        QCOMPARE(controller.activeWalkId(), walkIdB);
        QCOMPARE(stateSpy.count(), stateCountBeforeStale);

        // 5. 投递 B 的匹配完成回调 -> 正常结束回 Idle
        controller.onWalkFinished(walkIdB);
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(controller.activeWalkId(), quint64(0));
    }

    // 测试优先级：Held 期间屏蔽睡眠、提醒与漫步，且重复松手只产生一次终态
    void heldPriorityBlocksSleepReminderAndWalk()
    {
        PetController controller;
        QSignalSpy stateSpy(&controller, &PetController::stateChanged);
        QSignalSpy startWalkSpy(&controller, &PetController::startWalk);

        const QRect workArea(0, 0, 1000, 800);
        const QSize windowSize(180, 180);

        controller.onPressed();
        QCOMPARE(controller.state(), PetState::Held);
        QCOMPARE(stateSpy.count(), 1);

        // Held 期间依次塞入睡眠、提醒、定向漫步、随机漫步 -> 全都必须无效
        controller.onSleepRequested();
        controller.onAssistantReminder();
        QVERIFY(!controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 100));
        QVERIFY(!controller.tryStartRandomWalk(QPoint(300, 300), windowSize, workArea));

        QCOMPARE(controller.state(), PetState::Held);
        QCOMPARE(startWalkSpy.count(), 0);
        QCOMPARE(stateSpy.count(), 1);

        // 正常松手一次回到 Idle，重复松手不再产生多余状态变更
        controller.onReleased();
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(stateSpy.count(), 2);

        controller.onReleased();
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(stateSpy.count(), 2);
    }

    // 测试手动睡眠：隐藏、提醒与断屏都不吵醒，仅显式唤醒或直接按住才会离开 Sleeping
    void sleepPreservedAcrossHideReminderAndInterrupt()
    {
        PetController controller;
        QSignalSpy stopWalkSpy(&controller, &PetController::stopWalk);

        const QRect workArea(0, 0, 1000, 800);
        const QSize windowSize(180, 180);

        // 行走中点睡觉 -> 取消旧行走并进入 Sleeping
        QVERIFY(controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 120));
        controller.onSleepRequested();
        QCOMPARE(controller.state(), PetState::Sleeping);
        QCOMPARE(controller.activeWalkId(), quint64(0));
        QCOMPARE(stopWalkSpy.count(), 1);

        // 提醒、断屏、隐藏再显示都不改变手动睡眠
        controller.onAssistantReminder();
        controller.onEnvironmentInterrupted();
        controller.setVisible(false);
        controller.setVisible(true);
        QCOMPARE(controller.state(), PetState::Sleeping);

        // 显式唤醒 -> 回到 Idle
        controller.onWakeRequested();
        QCOMPARE(controller.state(), PetState::Idle);

        // 再次睡着后直接用鼠标按住 -> 立刻进入 Held，松手回 Idle
        controller.onSleepRequested();
        QCOMPARE(controller.state(), PetState::Sleeping);
        controller.onPressed();
        QCOMPARE(controller.state(), PetState::Held);
        controller.onReleased();
        QCOMPARE(controller.state(), PetState::Idle);
    }

    // 测试隐藏、关漫步、提醒与环境打断：统一取消旧行走并抑制迟到松手
    void hideDisableReminderAndInterruptCancelWalkAndHeld()
    {
        PetController controller;
        QSignalSpy stopWalkSpy(&controller, &PetController::stopWalk);

        const QRect workArea(0, 0, 1000, 800);
        const QSize windowSize(180, 180);

        // 1. 隐藏取消 Walking，且隐藏期间屏蔽漫步与按压
        QVERIFY(controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 100));
        controller.setVisible(false);
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(controller.activeWalkId(), quint64(0));
        QCOMPARE(stopWalkSpy.count(), 1);
        QVERIFY(!controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 100));
        controller.onPressed();
        QCOMPARE(controller.state(), PetState::Idle);

        // 2. 重新显示后关闭漫步开关 -> 取消正在进行的行走并禁止新漫步
        controller.setVisible(true);
        QVERIFY(controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 100));
        controller.setWalkEnabled(false);
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(stopWalkSpy.count(), 2);
        QVERIFY(!controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 100));

        // 3. 重新开启漫步后，助手提醒能让 Walking 停步回 Idle
        controller.setWalkEnabled(true);
        QVERIFY(controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 100));
        controller.onAssistantReminder();
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(stopWalkSpy.count(), 3);

        // 4. Held 中途断屏 -> 回 Idle；随后若进入睡眠再收到迟到松手，不得吵醒睡眠
        controller.onPressed();
        QCOMPARE(controller.state(), PetState::Held);
        controller.onEnvironmentInterrupted();
        QCOMPARE(controller.state(), PetState::Idle);
        controller.onSleepRequested();
        controller.onReleased(); // 迟到松手必须被拦截
        QCOMPARE(controller.state(), PetState::Sleeping);
    }

    // 测试无可移动空间：工作区宽度等于窗口宽度时维持 Idle，不发射 startWalk
    void noRoomToWalkStaysIdle()
    {
        PetController controller;
        QSignalSpy startWalkSpy(&controller, &PetController::startWalk);

        const QRect narrowWorkArea(0, 0, 180, 180);
        const QSize windowSize(180, 180);

        QVERIFY(!controller.tryStartWalk(QPoint(0, 0), windowSize, narrowWorkArea, 120));
        QVERIFY(!controller.tryStartRandomWalk(QPoint(0, 0), windowSize, narrowWorkArea));
        QCOMPARE(controller.state(), PetState::Idle);
        QCOMPARE(controller.activeWalkId(), quint64(0));
        QCOMPARE(startWalkSpy.count(), 0);
    }

    // 测试信号重入安全：stateChanged(Walking) 槽内立刻按住打断时，不得再发出过期 startWalk
    void reentrantPressDuringStateChangedSuppressesStartWalk()
    {
        PetController controller;
        QSignalSpy startWalkSpy(&controller, &PetController::startWalk);

        connect(&controller, &PetController::stateChanged, this, [&controller](PetState newState) {
            if (newState == PetState::Walking) {
                controller.onPressed();
            }
        });

        const QRect workArea(0, 0, 1000, 800);
        const QSize windowSize(180, 180);

        QVERIFY(controller.tryStartWalk(QPoint(300, 300), windowSize, workArea, 120));
        QCOMPARE(controller.state(), PetState::Held);
        QCOMPARE(controller.activeWalkId(), quint64(0));
        QCOMPARE(startWalkSpy.count(), 0);
    }
};

QTEST_GUILESS_MAIN(TestPetController)

#include "test_petcontroller.moc"
