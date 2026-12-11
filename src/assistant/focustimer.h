#ifndef FOCUSTIMER_H
#define FOCUSTIMER_H

#include <QDateTime>
#include <QObject>
#include <QTimer>

//番茄阶段枚举
enum class FocusPhase{
    Idle, //空闲
    Focusing, //专注中
    WaitingForBreak, //等待休息开始
    Breaking //休息中
};

class FocusTimer : public QObject
{
    Q_OBJECT
public:
    explicit FocusTimer(QObject *parent = nullptr);

    static constexpr int kDefaultFocusSeconds = (25 * 60); //默认专注时长（25分）
    static constexpr int kDefaultBreakSeconds = (5 * 60); //默认休息时长（5分）
    static constexpr int kTickIntervalMs = (500); //内部心跳间隔（500毫秒）
    FocusPhase phase() const; //查询阶段
    QDateTime deadlineUtc() const; //截止时刻
    int remainingSeconds(const QDateTime& nowUtc = QDateTime()) const; //查询剩余秒数

    bool startFocus(int durationSeconds = kDefaultFocusSeconds, const QDateTime& nowUtc = QDateTime()); //开始专注
    bool startBreak(int durationSeconds = kDefaultBreakSeconds, const QDateTime& nowUtc = QDateTime()); //开始休息
    void cancel(); //取消
    void check(const QDateTime& nowUtc = QDateTime()); //检查

signals:
    void phaseChanged(FocusPhase newPhase);
    void remainingChanged(int remainingSeconds);
    void breakDue();
    void breakFinished();

private:
    FocusPhase phase_ = FocusPhase::Idle; //当前阶段(默认空闲)
    QDateTime deadlineUtc_; //UTC截止阶段
    QTimer tickTimer_; //低频心跳定时器
    int lastEmittedRemainingSec_ = 0; //上次发出的剩余秒数

    static QDateTime resolveUtcTime(const QDateTime& nowUtc); //规范化 UTC 时间（小助手）
    void transitionTo(FocusPhase newPhase); //集中切换阶段
    void emitRemainingIfChanged(int seconds); //变化时发剩余秒数
};

#endif // FOCUSTIMER_H
