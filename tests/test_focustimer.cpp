#include <QDate>
#include <QDateTime>
#include <QSignalSpy>
#include <QTime>
#include <QTimeZone>
#include <QtTest>

#include "assistant/focustimer.h"

class TestFocusTimer : public QObject
{
    Q_OBJECT

private slots:
    // 1. 拒绝非法时长与非法阶段转换
    void rejectsInvalidDurationAndPhaseTransitions()
    {
        FocusTimer timer;
        QSignalSpy phaseSpy(&timer, &FocusTimer::phaseChanged);
        QSignalSpy remainingSpy(&timer, &FocusTimer::remainingChanged);
        QSignalSpy breakDueSpy(&timer, &FocusTimer::breakDue);
        QSignalSpy breakFinishedSpy(&timer, &FocusTimer::breakFinished);

        const QDateTime t0(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());

        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QVERIFY(!timer.deadlineUtc().isValid());
        QCOMPARE(timer.remainingSeconds(t0), 0);

        // 非正时长拒绝启动专注
        QVERIFY(!timer.startFocus(0, t0));
        QVERIFY(!timer.startFocus(-60, t0));
        // 空闲态不允许直接开始休息
        QVERIFY(!timer.startBreak(300, t0));
        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QCOMPARE(phaseSpy.count(), 0);
        QCOMPARE(remainingSpy.count(), 0);

        // 正常进入专注后，不允许重复开始专注或跳过等待直接休息
        QVERIFY(timer.startFocus(60, t0));
        QVERIFY(!timer.startFocus(60, t0.addSecs(1)));
        QVERIFY(!timer.startBreak(30, t0.addSecs(1)));
        QCOMPARE(timer.phase(), FocusPhase::Focusing);

        // 到期进入等待休息后，非正休息时长应被拒绝且保持在 WaitingForBreak
        timer.check(t0.addSecs(60));
        QCOMPARE(timer.phase(), FocusPhase::WaitingForBreak);
        QCOMPARE(breakDueSpy.count(), 1);
        QVERIFY(!timer.startBreak(0, t0.addSecs(61)));
        QVERIFY(!timer.startBreak(-5, t0.addSecs(61)));
        QVERIFY(!timer.startFocus(60, t0.addSecs(61)));
        QCOMPARE(timer.phase(), FocusPhase::WaitingForBreak);
        QCOMPARE(breakFinishedSpy.count(), 0);
    }

    // 2. 完整的专注 -> 等待休息 -> 手动确认休息 -> 休息结束流程（含向上取整边界）
    void fullFocusAndBreakCycleWithManualConfirmation()
    {
        FocusTimer timer;
        QSignalSpy phaseSpy(&timer, &FocusTimer::phaseChanged);
        QSignalSpy remainingSpy(&timer, &FocusTimer::remainingChanged);
        QSignalSpy breakDueSpy(&timer, &FocusTimer::breakDue);
        QSignalSpy breakFinishedSpy(&timer, &FocusTimer::breakFinished);

        const QDateTime t0(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());

        // 启动默认 25 分钟（1500 秒）专注
        QVERIFY(timer.startFocus(FocusTimer::kDefaultFocusSeconds, t0));
        QCOMPARE(timer.phase(), FocusPhase::Focusing);
        QCOMPARE(timer.deadlineUtc(), t0.addSecs(1500));
        QCOMPARE(timer.remainingSeconds(t0), 1500);
        QCOMPARE(phaseSpy.count(), 1);
        QCOMPARE(remainingSpy.count(), 1);
        QCOMPARE(remainingSpy.last().at(0).toInt(), 1500);

        // 向上取整边界：过了 1ms 仍显示 1500 秒；仅剩 1ms 时显示 1 秒且未到期
        QCOMPARE(timer.remainingSeconds(t0.addMSecs(1)), 1500);
        QCOMPARE(timer.remainingSeconds(t0.addMSecs(1000)), 1499);
        const QDateTime oneMsBeforeDue = t0.addSecs(1500).addMSecs(-1);
        timer.check(oneMsBeforeDue);
        QCOMPARE(timer.phase(), FocusPhase::Focusing);
        QCOMPARE(timer.remainingSeconds(oneMsBeforeDue), 1);
        QCOMPARE(breakDueSpy.count(), 0);

        // 精准到达截止时刻 -> 进入等待休息，发出一次 breakDue
        const QDateTime focusDueTime = t0.addSecs(1500);
        timer.check(focusDueTime);
        QCOMPARE(timer.phase(), FocusPhase::WaitingForBreak);
        QVERIFY(!timer.deadlineUtc().isValid());
        QCOMPARE(timer.remainingSeconds(focusDueTime), 0);
        QCOMPARE(breakDueSpy.count(), 1);
        QCOMPARE(remainingSpy.last().at(0).toInt(), 0);

        // 延迟 3 分钟后用户才手动点“开始休息” -> 休息截止时间必须按实际确认时刻计算
        const QDateTime confirmTime = focusDueTime.addSecs(180);
        QVERIFY(timer.startBreak(FocusTimer::kDefaultBreakSeconds, confirmTime));
        QCOMPARE(timer.phase(), FocusPhase::Breaking);
        QCOMPARE(timer.deadlineUtc(), confirmTime.addSecs(300));
        QCOMPARE(timer.remainingSeconds(confirmTime), 300);

        // 休息精准到期 -> 回到 Idle，发出一次 breakFinished
        timer.check(confirmTime.addSecs(300));
        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QVERIFY(!timer.deadlineUtc().isValid());
        QCOMPARE(timer.remainingSeconds(confirmTime.addSecs(300)), 0);
        QCOMPARE(breakFinishedSpy.count(), 1);
    }

    // 3. 重复检查与电脑跨休眠越过多个周期：均只结算一次，不补跑多轮
    void duplicateCheckAndSleepAcrossCyclesSettleOnce()
    {
        FocusTimer timer;
        QSignalSpy phaseSpy(&timer, &FocusTimer::phaseChanged);
        QSignalSpy breakDueSpy(&timer, &FocusTimer::breakDue);
        QSignalSpy breakFinishedSpy(&timer, &FocusTimer::breakFinished);

        const QDateTime t0(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());
        QVERIFY(timer.startFocus(1500, t0));

        // 模拟电脑合盖休眠 3 小时（越过 7 个以上番茄周期）
        const QDateTime wakeTime = t0.addSecs(3 * 3600);
        timer.check(wakeTime);
        QCOMPARE(timer.phase(), FocusPhase::WaitingForBreak);
        QCOMPARE(breakDueSpy.count(), 1);
        QCOMPARE(breakFinishedSpy.count(), 0);

        // 在同一时刻与更晚时刻反复 check，绝不重复触发到期事件
        const int phaseCountAfterSettle = phaseSpy.count();
        timer.check(wakeTime);
        timer.check(wakeTime.addSecs(10));
        timer.check(wakeTime.addSecs(3600));
        QCOMPARE(breakDueSpy.count(), 1);
        QCOMPARE(phaseSpy.count(), phaseCountAfterSettle);

        // 休息阶段同样测试跨休眠与重复 check
        QVERIFY(timer.startBreak(300, wakeTime.addSecs(5)));
        const QDateTime breakWakeTime = wakeTime.addSecs(2 * 3600);
        timer.check(breakWakeTime);
        timer.check(breakWakeTime);
        timer.check(breakWakeTime.addSecs(60));
        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QCOMPARE(breakFinishedSpy.count(), 1);
    }

    // 4. 手动校时：调慢时钟增加剩余时间，调快越过截止点立刻单次结算
    void manualClockAdjustmentUpdatesRemainingAndSettles()
    {
        FocusTimer timer;
        QSignalSpy remainingSpy(&timer, &FocusTimer::remainingChanged);
        QSignalSpy breakDueSpy(&timer, &FocusTimer::breakDue);

        const QDateTime t0(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());
        QVERIFY(timer.startFocus(1500, t0));

        // 正常推进 10 分钟，剩 900 秒
        timer.check(t0.addSecs(600));
        QCOMPARE(remainingSpy.last().at(0).toInt(), 900);

        // 手动把系统时钟往回调早 5 分钟 -> 剩余时间自动更新为 1200 秒
        timer.check(t0.addSecs(300));
        QCOMPARE(timer.phase(), FocusPhase::Focusing);
        QCOMPARE(timer.remainingSeconds(t0.addSecs(300)), 1200);
        QCOMPARE(remainingSpy.last().at(0).toInt(), 1200);

        // 手动把系统时钟往后拨快越过截止点 -> 立即结算一次
        timer.check(t0.addSecs(2000));
        QCOMPARE(timer.phase(), FocusPhase::WaitingForBreak);
        QCOMPARE(breakDueSpy.count(), 1);
        QCOMPARE(remainingSpy.last().at(0).toInt(), 0);
    }

    // 5. 任意活跃阶段取消均回到空闲、清除截止时刻，且不误发到期信号
    void cancelFromEachActivePhaseResetsCleanly()
    {
        FocusTimer timer;
        QSignalSpy phaseSpy(&timer, &FocusTimer::phaseChanged);
        QSignalSpy breakDueSpy(&timer, &FocusTimer::breakDue);
        QSignalSpy breakFinishedSpy(&timer, &FocusTimer::breakFinished);

        const QDateTime t0(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());

        // 空闲态取消无副作用
        timer.cancel();
        QCOMPARE(phaseSpy.count(), 0);

        // 专注中取消
        QVERIFY(timer.startFocus(600, t0));
        timer.cancel();
        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QVERIFY(!timer.deadlineUtc().isValid());
        QCOMPARE(timer.remainingSeconds(t0), 0);
        QCOMPARE(breakDueSpy.count(), 0);

        // 等待休息阶段取消（跳过休息）
        QVERIFY(timer.startFocus(60, t0));
        timer.check(t0.addSecs(60));
        QCOMPARE(timer.phase(), FocusPhase::WaitingForBreak);
        timer.cancel();
        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QVERIFY(!timer.deadlineUtc().isValid());

        // 休息中取消
        QVERIFY(timer.startFocus(60, t0.addSecs(100)));
        timer.check(t0.addSecs(160));
        QVERIFY(timer.startBreak(300, t0.addSecs(170)));
        timer.cancel();
        QCOMPARE(timer.phase(), FocusPhase::Idle);
        QVERIFY(!timer.deadlineUtc().isValid());
        QCOMPARE(breakFinishedSpy.count(), 0);
    }

    // 6. 阶段先变化再发信号，并验证同步槽函数重入安全
    void phaseChangesBeforeNotificationAndReentrantSafe()
    {
        FocusTimer timer;
        const QDateTime t0(QDate(2026, 12, 8), QTime(12, 0, 0), QTimeZone::utc());

        bool sawWaitingInBreakDue = false;
        bool sawInvalidDeadlineInBreakDue = false;
        connect(&timer, &FocusTimer::breakDue, &timer, [&]() {
            sawWaitingInBreakDue = (timer.phase() == FocusPhase::WaitingForBreak);
            sawInvalidDeadlineInBreakDue = !timer.deadlineUtc().isValid();
        });

        bool sawIdleInBreakFinished = false;
        connect(&timer, &FocusTimer::breakFinished, &timer, [&]() {
            sawIdleInBreakFinished = (timer.phase() == FocusPhase::Idle);
        });

        QVERIFY(timer.startFocus(30, t0));
        timer.check(t0.addSecs(30));
        QVERIFY(sawWaitingInBreakDue);
        QVERIFY(sawInvalidDeadlineInBreakDue);

        QVERIFY(timer.startBreak(10, t0.addSecs(35)));
        timer.check(t0.addSecs(45));
        QVERIFY(sawIdleInBreakFinished);

        // 重入测试：在 cancel() 触发 phaseChanged(Idle) 时立刻开启新一轮专注
        const QDateTime restartTime = t0.addSecs(200);
        bool reentered = false;
        QSignalSpy remainingSpy(&timer, &FocusTimer::remainingChanged);
        connect(&timer, &FocusTimer::phaseChanged, &timer, [&](FocusPhase newPhase) {
            if (newPhase == FocusPhase::Idle && !reentered) {
                reentered = true;
                QVERIFY(timer.startFocus(90, restartTime));
            }
        });

        QVERIFY(timer.startFocus(60, t0.addSecs(100)));
        timer.cancel();

        // cancel() 返回后，新开启的 90 秒专注不能被旧的 remainingChanged(0) 覆盖
        QVERIFY(reentered);
        QCOMPARE(timer.phase(), FocusPhase::Focusing);
        QCOMPARE(timer.remainingSeconds(restartTime), 90);
        QCOMPARE(remainingSpy.last().at(0).toInt(), 90);
    }
};

QTEST_GUILESS_MAIN(TestFocusTimer)
#include "test_focustimer.moc"
