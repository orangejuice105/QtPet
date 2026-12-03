#include "petcontroller.h"
#include <QRandomGenerator>
#include "core/screenbounds.h"
#include <cstdlib>
#include <algorithm>

PetController::PetController(QObject *parent) : QObject(parent) {
    decisionTimer_.setSingleShot(true); //设置为单次触发
    connect(&decisionTimer_,&QTimer::timeout,this,[this](){
        //满足三前提则发送信号
        if(isVisible_ && isWalkEnabled_ && state_ == PetState::Idle){
            emit walkDecisionRequested();
        }
    });
    scheduleNextDecision();
}

PetState PetController::state() const{
    return state_;
}
bool PetController::isVisible() const{
    return isVisible_;
}
bool PetController::isWalkEnabled() const{
    return isWalkEnabled_;
}
quint64 PetController::activeWalkId() const{
    return activeWalkId_;
}

void PetController::transitionTo(PetState newState){
    if(state_ == newState){
        return;
    }
    //真的发生变化才修改并发出信号
    state_ = newState;
    emit stateChanged(state_);
    return;
}

void PetController::cancelActiveWalk(){
    if(activeWalkId_ == 0){
        return;
    }

    //先清零在发出停止信号
    activeWalkId_ = 0;
    emit stopWalk();
    return;
}

void PetController::scheduleNextDecision(){
    //不满足三前提(显示在屏幕上”且“开了自动漫步”且“处于Idle空闲待机)时清掉旧倒计时
    if(!(isVisible_ && isWalkEnabled_ && state_ == PetState::Idle)){
        decisionTimer_.stop();
        return;
    }

    //生成随机时间
    int delayMs = QRandomGenerator::global()->bounded(3000,6001);
    decisionTimer_.start(delayMs); //预约下一次提醒
    return;
}

void PetController::onPressed(){
    //处于隐藏或者抓着的状态时直接返回
    if(!isVisible_ || state_ == PetState::Held){
        return;
    }

    decisionTimer_.stop(); //抓着时停止漫步倒计时
    cancelActiveWalk(); //如果原先在散步则废旧walkId并发stopWalk()停步
    transitionTo(PetState::Held); //最后切到Held并发出stateChanged
}

void PetController::onReleased(){
    if (state_ != PetState::Held) return;

    transitionTo(PetState::Idle);
    scheduleNextDecision();
}

void PetController::onSleepRequested(){
    if (!isVisible_ || state_ == PetState::Held || state_ == PetState::Sleeping) return;

    decisionTimer_.stop();
    cancelActiveWalk();
    transitionTo(PetState::Sleeping);
}

void PetController::onWakeRequested(){
    if (state_ != PetState::Sleeping) return;

    transitionTo(PetState::Idle);
    scheduleNextDecision();
}

void PetController::setVisible(bool visible){
    if (isVisible_ == visible) return;

    isVisible_ = visible;

    //设置隐藏
    if(!visible){
        decisionTimer_.stop();
        cancelActiveWalk();
        if(state_ == PetState::Walking || state_ == PetState::Held){
            transitionTo(PetState::Idle);
        }
    }
    //设置显示
    else{
        scheduleNextDecision();
    }
}

void PetController::setWalkEnabled(bool enabled){
    if (isWalkEnabled_ == enabled) return;

    isWalkEnabled_ = enabled;

    //设置关闭
    if(!enabled){
        decisionTimer_.stop();
        if(state_ == PetState::Walking){
            cancelActiveWalk();
            transitionTo(PetState::Idle);
        }
    }
    //设置开启
    else{
        scheduleNextDecision();
    }
}

void PetController::onAssistantReminder(){
    if (state_ != PetState::Walking) return;

    cancelActiveWalk();
    transitionTo(PetState::Idle);
    scheduleNextDecision();
}

void PetController::onEnvironmentInterrupted(){
    if (state_ != PetState::Walking && state_ != PetState::Held) return;

    decisionTimer_.stop();
    cancelActiveWalk();
    transitionTo(PetState::Idle);
    scheduleNextDecision();
}

void PetController::onWalkFinished(quint64 walkId){
    //防止过期旧动画误入
    if (state_ != PetState::Walking || walkId == 0 || walkId != activeWalkId_) return;

    activeWalkId_ = 0;
    transitionTo(PetState::Idle);
    scheduleNextDecision();
}

bool PetController::tryStartWalk(const QPoint& currentPos,const QSize& windowSize,const QRect& workArea,int deltaX){
    //不能走的情况直接返回
    if(!(isVisible_ && isWalkEnabled_ && state_ == PetState::Idle))return false;

    //遇到屏幕工作区突然失效，先重启倒计时再返回
    if(!workArea.isValid() || !windowSize.isValid()){
        scheduleNextDecision();
        return false;
    }

    //计算安全终点并检验是否真的能动
    QPoint proposedTarget = QPoint(currentPos.x() + deltaX,currentPos.y()); //原始计划终点
    QPoint targetPos = ScreenBounds::clampTopLeft(proposedTarget,windowSize,workArea); //夹紧后的安全终点
    //如果撞死墙或工作区太窄挪不动
    if(targetPos == currentPos){
        scheduleNextDecision();
        return false;
    }

    //计算耗时和朝向
    int distance = std::abs(targetPos.x() - currentPos.x()) + std::abs(targetPos.y() - currentPos.y());
    int durationMs = std::clamp(distance * 1000 / 80,400,4000); //按大约每秒 80 逻辑像素的舒服步速算时长并夹在[400, 4000] 毫秒之间
    bool facingLeft = (targetPos.x() < currentPos.x());

    //更新状态并发出命令信号
    decisionTimer_.stop();
    nextWalkId_++;
    const quint64 walkId = nextWalkId_;
    activeWalkId_ = walkId;

    transitionTo(PetState::Walking);

    if(state_ == PetState::Walking && activeWalkId_ == walkId){
        emit startWalk(walkId,targetPos,durationMs,facingLeft);
    }
    return true;
}

bool PetController::tryStartRandomWalk(const QPoint& currentPos, const QSize& windowSize, const QRect& workArea){
    if (!(isVisible_ && isWalkEnabled_ && state_ == PetState::Idle)) return false;

    //随机抽一个80~220像素的步长
    int step = QRandomGenerator::global()->bounded(80,221);
    //随机抽方向
    int direction = (QRandomGenerator::global()->bounded(2) == 0) ? -1 : 1;

    int deltaX = step * direction;
    if(tryStartWalk(currentPos,windowSize,workArea,deltaX)){
        return true;
    }
    return tryStartWalk(currentPos,windowSize,workArea,-deltaX);
}










