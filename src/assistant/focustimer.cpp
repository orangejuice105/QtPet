#include "focustimer.h"

FocusTimer::FocusTimer(QObject *parent) : QObject(parent){
    tickTimer_.setSingleShot(false); //心跳定时器设为周期触发
    tickTimer_.setInterval(kTickIntervalMs); //设置心跳间隔
    connect(&tickTimer_,&QTimer::timeout,this,[this](){check();});
}

FocusPhase FocusTimer::phase() const{
    return phase_;
}

QDateTime FocusTimer::deadlineUtc() const{
    return deadlineUtc_;
}

QDateTime FocusTimer::resolveUtcTime(const QDateTime& nowUtc){
    if(nowUtc.isValid()){
        return nowUtc.toUTC();
    }
    else{
        return QDateTime::currentDateTimeUtc();
    }
}

int FocusTimer::remainingSeconds(const QDateTime& nowUtc) const{
    if((phase_ != FocusPhase::Focusing && phase_ != FocusPhase::Breaking) || !deadlineUtc_.isValid()){
        return 0;
    }
    //算剩余毫秒
    QDateTime effectiveNow = resolveUtcTime(nowUtc); //得到规范化的当前时间
    qint64 remainingMs = effectiveNow.msecsTo(deadlineUtc_);

    if(remainingMs <= 0){
        return 0;
    }

    //向上取整到秒
    return static_cast<int>((remainingMs + 999) / 1000);
}

void FocusTimer::transitionTo(FocusPhase newPhase){
    if(phase_ == newPhase)return;

    phase_ = newPhase;
    emit phaseChanged(phase_);
}

void FocusTimer::emitRemainingIfChanged(int seconds){
    if(seconds == lastEmittedRemainingSec_)return;

    lastEmittedRemainingSec_ = seconds;
    emit remainingChanged(seconds);
}

bool FocusTimer::startFocus(int durationSeconds, const QDateTime& nowUtc){
    //如果不处于空闲阶段或者专注时长小于0
    if(phase_ != FocusPhase::Idle || durationSeconds <= 0){
        return false;
    }

    QDateTime effectiveNow = resolveUtcTime(nowUtc);
    deadlineUtc_ = effectiveNow.addSecs(durationSeconds);

    //启动心跳计时器
    tickTimer_.start();
    transitionTo(FocusPhase::Focusing); //切阶段并发信号
    if(phase_ == FocusPhase::Focusing){
        emitRemainingIfChanged(remainingSeconds(effectiveNow));
    }
    return true;
}

bool FocusTimer::startBreak(int durationSeconds, const QDateTime& nowUtc){
    if(phase_ != FocusPhase::WaitingForBreak || durationSeconds <= 0){
        return false;
    }

    QDateTime effectiveNow = resolveUtcTime(nowUtc);
    deadlineUtc_ = effectiveNow.addSecs(durationSeconds);

    //启动心跳计时器
    tickTimer_.start();
    transitionTo(FocusPhase::Breaking); //切阶段并发信号
    if(phase_ == FocusPhase::Breaking){
        emitRemainingIfChanged(remainingSeconds(effectiveNow));
    }
    return true;
}

void FocusTimer::cancel(){
    if(phase_ == FocusPhase::Idle){
        return;
    }

    tickTimer_.stop();
    deadlineUtc_ = QDateTime(); //重置为默认无效时间
    transitionTo(FocusPhase::Idle);
    if (phase_ == FocusPhase::Idle)emitRemainingIfChanged(0); //让界面倒计时归零
}

void FocusTimer::check(const QDateTime& nowUtc){
    if((phase_ != FocusPhase::Focusing && phase_ != FocusPhase::Breaking) || !deadlineUtc_.isValid()){
        return;
    }

    QDateTime effectiveNow = resolveUtcTime(nowUtc);
    const qint64 remainingMs = effectiveNow.msecsTo(deadlineUtc_);

    if(remainingMs > 0){
        emitRemainingIfChanged(remainingSeconds(effectiveNow));
    }
    else{
        FocusPhase finishedPhase = phase_;
        tickTimer_.stop();
        deadlineUtc_ = QDateTime();

        FocusPhase nextPhase;
        if(finishedPhase == FocusPhase::Focusing){
            nextPhase = FocusPhase::WaitingForBreak;
        }
        else{
            nextPhase = FocusPhase::Idle;
        }

        transitionTo(nextPhase);

        //确认刚才的 phaseChanged 槽函数没有把阶段切走
        if(phase_ == nextPhase){
            emitRemainingIfChanged(0);
        }
        if(finishedPhase == FocusPhase::Focusing){
            emit breakDue();
        }
        else{
            emit breakFinished();
        }
    }
}



























