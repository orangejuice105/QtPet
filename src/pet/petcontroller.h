#ifndef PETCONTROLLER_H
#define PETCONTROLLER_H
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QTimer>

//状态枚举
enum class PetState{
    Idle,
    Walking,
    Sleeping,
    Held
};

class PetController :public QObject
{
    Q_OBJECT
public:
    explicit PetController(QObject *parent = nullptr);

    PetState state() const; //查询状态
    quint64 activeWalkId() const; //当前生效的行走编号
    bool isVisible() const; //当前是否可见
    bool isWalkEnabled() const; //是否允许自动漫步

    void onPressed(); //左键按下
    void onReleased(); //左键松开
    void onSleepRequested(); //从菜单发出睡觉请求
    void onWakeRequested(); //从菜单发出唤醒请求

    void setVisible(bool visible); //设置宠物是否可见（托盘隐藏 / 恢复显示）
    void setWalkEnabled(bool enabled); //开关“是否允许自动漫步”偏好
    void onAssistantReminder(); //	番茄钟/待办提醒到达时通知角色
    void onEnvironmentInterrupted(); //拔屏、改缩放、取消手势等环境突发打断

    void onWalkFinished(quint64 walkId); //位移动画播完时回调
    bool tryStartWalk(const QPoint& currentPos,const QSize& windowSize,const QRect& workArea,int deltaX); //按指定水平步长尝试发起一次行走
    bool tryStartRandomWalk(const QPoint& currentPos, const QSize& windowSize, const QRect& workArea); //随机抽方向与步长，发起一次自动漫步


signals:
    void stateChanged(PetState newState);
    void startWalk(quint64 walkId, const QPoint& targetPos, int durationMs, bool facingLeft);
    void stopWalk();
    void walkDecisionRequested();

private:
    PetState state_ = PetState::Idle; //当前唯一合法状态
    bool isVisible_ = true; //当前是否可见
    bool isWalkEnabled_ = true; //是否允许自动漫步
    quint64 nextWalkId_ = 0; //递增发号器
    quint64 activeWalkId_ = 0; //当前生效的行走编号
    QTimer decisionTimer_; //单次随机决策定时器

    void transitionTo(PetState newState); //集中修改state_,仅在真的变化时发stateChanged
    void cancelActiveWalk(); //先清零作废 activeWalkId_，再发 stopWalk()
    void scheduleNextDecision(); //检查三前提，满足则随机预约下一次决策，否则停表
};

#endif // PETCONTROLLER_H
