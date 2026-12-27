#ifndef PETWINDOW_H
#define PETWINDOW_H

#include <QWidget>
#include <QPixmap>
#include <QMenu>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QTimer>
#include "animation/frameplayer.h"
#include "assets/characterpackloader.h"
#include <QActionGroup>
#include <QList>
#include <QPropertyAnimation>
#include "core/screenbounds.h"
#include "pet/petcontroller.h"
#include <QSystemTrayIcon>
#include <QAction>
#include <QScreen>
#include "settings/preferences.h"

class PetWindow : public QWidget
{
    Q_OBJECT

public:
    explicit PetWindow(QWidget *parent = nullptr);

    void handleAssistantReminder(const QString& message); //处理助手提醒入口

    ~PetWindow() override;

protected:
    void paintEvent(QPaintEvent *event) override; //重绘窗口
    void contextMenuEvent(QContextMenuEvent *event) override; //右键菜单
    void mousePressEvent(QMouseEvent *event) override; //鼠标按下
    void mouseMoveEvent(QMouseEvent *event) override; //鼠标移动
    void mouseReleaseEvent(QMouseEvent *event) override; //鼠标松开

signals:
    void openAssistantRequested(); //请求打开助手面板信号

private:
    bool isOnTop_ = true; //默认置顶
    void setAlwaysOnTop(bool enabled);

    bool isPressed_ = false; //左键是否按下
    bool isDragging_ = false; //是否进入拖动状态
    QPoint pressGlobalPos_; //鼠标刚按下时的全局坐标
    QPoint dragOffset_; //鼠标相对窗口左上角的偏移量

    QString greetingText_; //当前要显示的问候语
    QTimer greetingTimer_; //让气泡自动消失的定时器
    void showGreeting(const QString& text); //触发显示问候并开始倒计时

    FramePlayer framePlayer_; //帧播放器
    QSize petCanvasSize_ = {120,120}; //角色逻辑画布上限尺寸
    QPoint footAnchor_ = {90,150}; //窗口内的脚底锚点坐标
    QString currentCharacterId_ = QStringLiteral("xiaohei"); //当前生效角色包 ID
    QString currentCharacterName_ = QStringLiteral("罗小黑"); //当前生效角色名称
    bool defaultFacingLeft_ = true; //当前角色默认素材朝向（true 表示默认朝左）
    bool allowMirror_ = true; //当前角色是否允许水平镜像
    QString pendingCharacterId_; //拖动（Held）期间收到的待切角色 ID（仅保留最新一次）
    QPixmap trayIconPixmap_; //当前角色用于系统托盘展示的待机图标帧
    QList<CharacterPackEntry> scannedPacks_; //最近一次扫描到的合法角色包条目
    QStringList lastScanErrors_; //最近一次扫描发现的冲突或损坏包诊断信息

    void initializeCharacterPack(const QString& preferredCharacterId); //启动时加载上次角色或安全回退内置包
    void computeWindowGeometry(const QSize& canvasSize,
                               const QPoint& packFootAnchor,
                               QSize* outWindowSize,
                               QPoint* outWindowFootAnchor) const; //根据角色画布与锚点计算窗口尺寸和窗口内脚底锚点
    bool applyCharacterPack(const CharacterPack& pack, bool persistSelection, bool alignFoot); //原子提交已加载角色包
    void requestCharacterSwitch(const QString& characterId); //发起热切换（Held 时延迟，失败保留旧角色）
    void flushPendingCharacterSwitch(); //离开 Held 后执行挂起的最新换包请求
    void rebuildCharacterMenu(); //动态刷新右键/托盘菜单里的“切换角色”子菜单
    void updateTrayAppearance(); //按当前角色刷新系统托盘图标与悬停提示

    PetController controller_; //行为状态机大脑
    QPropertyAnimation walkAnimation_; //驱动窗口平滑移动的属性动画
    quint64 currentAnimWalkId_ = 0; //记录当前正在播的动画对应哪张 walkId 通行证
    QList<ScreenInfo> collectScreenSnapshots() const; //从系统采集所有真实屏幕的工作区快照
    QRect currentScreenWorkArea() const; //获取小黑当前所在屏幕的可用工作区
    void applyState(PetState state,bool forcePlay = false); //根据大脑最新状态切换对应动画片段

    QMenu contextMenu_; //右键与托盘共享的唯一菜单
    QMenu* characterMenu_ = nullptr; //“切换角色”子菜单（每次打开动态扫描刷新）
    QActionGroup* characterActionGroup_ = nullptr; //保证角色菜单单选勾选互斥
    QSystemTrayIcon* trayIcon_ = nullptr; //系统托盘图标（仅在托盘可用时创建，挂 this 为父对象自动析构）
    QAction* showHideAction_ = nullptr; //“隐藏桌宠 / 显示桌宠”切换动作
    QAction* recoverAction_ = nullptr; //“找回桌宠”动作（一键移回主屏正中央）
    QAction* stayOnTopAction_ = nullptr; //“置顶”可勾选动作
    QAction* autoWalkAction_ = nullptr; //“自动漫步”可勾选动作
    QAction* sleepToggleAction_ = nullptr; //“睡觉 / 唤醒”切换动作
    QAction* exitAction_ = nullptr; //“退出”动作
    void setupMenuAndTray(); //初始化共享菜单、绑定各 QAction 信号并创建托盘图标
    void syncMenuActions(); //菜单弹出前统一刷新文案与勾选框
    void hidePet(); //隐藏到托盘
    void showPet(); //恢复显示
    void recoverToPrimaryCenter(); //中断旧行走并移到主屏工作区正中央显示

    QTimer screenRefreshTimer_; //屏幕拓扑变化防抖定时器（单次触发 50ms）
    void setupScreenListeners(); //初始化防抖定时器并监听拔屏、加屏、主屏与工作区变化
    void connectScreenSignals(QScreen *scr); //给单块 QScreen 绑定 availableGeometryChanged 信号
    void scheduleScreenTopologyRefresh(); //重启 50ms 防抖倒计时
    void handleScreenTopologyChanged(); //几何稳定后：清残留手势、停旧行走、按最新快照找回合法位置

    Preferences preferences_; //管理settings.ini
    void savePreferences() const; //保存此刻的快照

    QAction* assistantAction_ = nullptr; //菜单里的“番茄助手”动作
};
#endif // PETWINDOW_H
