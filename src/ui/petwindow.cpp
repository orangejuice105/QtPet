#include "petwindow.h"
#include <QPainter>
#include <QApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>
#include <QIcon>

PetWindow::PetWindow(QWidget *parent)
    : QWidget(parent)
{
    //设置窗口为无边框
    setWindowFlag(Qt::FramelessWindowHint,true);
    //读回上次偏好
    const PetPreferences savedPrefs = preferences_.load();
    isOnTop_ = savedPrefs.alwaysOnTop;

    //设置窗口置顶
    setWindowFlag(Qt::WindowStaysOnTopHint,isOnTop_);

    setAttribute(Qt::WA_TranslucentBackground); //设置当前窗口为透明背景
    setFixedSize(180,180); //设置窗口尺寸

    //加载每张gif图并连接和播放
    framePlayer_.loadClip(PetClip::Idle,QStringLiteral(":/pet/idle.gif"));
    framePlayer_.loadClip(PetClip::Sleep,QStringLiteral(":/pet/sleep.gif"));
    framePlayer_.loadClip(PetClip::Walk,QStringLiteral(":/pet/walk.gif"));
    connect(&framePlayer_,&FramePlayer::frameChanged,this,[this](){update();});
    framePlayer_.play(PetClip::Idle);


    //初始化单次定时器
    greetingTimer_.setSingleShot(true); //单次触发模式
    connect(&greetingTimer_,&QTimer::timeout,this,[this](){
        greetingText_.clear();
        update();
    });

    //初始化walkAnimation_
    walkAnimation_.setTargetObject(this);
    walkAnimation_.setPropertyName("pos");
    connect(&walkAnimation_,&QPropertyAnimation::finished,this,[this](){
        const quint64 finishedWalkId = currentAnimWalkId_;
        currentAnimWalkId_ = 0;
        controller_.onWalkFinished(finishedWalkId);
    });

    //接上 controller_ 的 4 条信
    connect(&controller_,&PetController::stateChanged,this,[this](PetState newState){
        applyState(newState);
    });
    connect(&controller_,&PetController::walkDecisionRequested,this,[this](){
        controller_.tryStartRandomWalk(pos(), size(), currentScreenWorkArea());
    });
    connect(&controller_,&PetController::stopWalk,this,[this](){
        currentAnimWalkId_ = 0;
        walkAnimation_.stop();
    });
    connect(&controller_,&PetController::startWalk,this,[this](quint64 walkId, const QPoint& targetPos, int durationMs, bool facingLeft){
        walkAnimation_.stop();
        currentAnimWalkId_ = walkId;
        framePlayer_.setMirrored(!facingLeft);
        walkAnimation_.setStartValue(pos());
        walkAnimation_.setEndValue(targetPos);
        walkAnimation_.setDuration(durationMs);
        walkAnimation_.start();
    });

    controller_.setWalkEnabled(savedPrefs.walkEnabled);
    const QList<ScreenInfo> snapshots = collectScreenSnapshots();
    //如果有偏好记录“恢复漫步 + 恢复位置 + 临走存档”
    if(savedPrefs.hasLastPos){
        move(ScreenBounds::restoreTopLeft(savedPrefs.lastPos, size(), snapshots, savedPrefs.lastScreenName));
    }
    else{
        //让开机时落位到主屏正中央
        QRect primaryArea = ScreenBounds::primaryWorkArea(collectScreenSnapshots()); //主屏可用工作区
        if(primaryArea.isValid()){
            move(ScreenBounds::centerInWorkArea(size(),primaryArea));
        }
    }

    setupMenuAndTray();
    setupScreenListeners();
    //加入退出自动存档线
    if(qApp){
        connect(qApp, &QCoreApplication::aboutToQuit, this, &PetWindow::savePreferences);
    }
}

PetWindow::~PetWindow() = default;

void PetWindow::paintEvent(QPaintEvent *){
    QPainter painter(this);
    //规定图片绘画区域

    //先将图片区域清成全透明，防止上一帧留下残影
    painter.setCompositionMode(QPainter::CompositionMode_Source); //切换成覆盖模式
    painter.fillRect(rect(),Qt::transparent); //刷成全透明
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver); //切回正常叠加模式

    //取当前帧
    QPixmap currentFrame = framePlayer_.currentFrame();
    if(currentFrame.isNull())return;

    //保持纵横比缩放后的绘制尺寸
    QSize drawSize = currentFrame.size().scaled(petCanvasSize_,Qt::KeepAspectRatio);
    //目标矩形的左上角X
    int drawX = footAnchor_.x() - drawSize.width() / 2; //左右居中对齐脚底点

    double footAnchorRatio = framePlayer_.currentFootAnchorRatio(); //脚底比例
    int visibleFootOffsetY = qRound(drawSize.height() * footAnchorRatio); //锁放后从图片顶边到可见脚底的竖直像素距离

    //目标矩形的左上角Y
    int drawY = footAnchor_.y() - visibleFootOffsetY; //让图片刚好踩在脚底线上

    QRect target(drawX,drawY,drawSize.width(),drawSize.height());

    painter.setRenderHint(QPainter::SmoothPixmapTransform,true); //开启平滑缩放抗锯齿
    //绘图，将已经加载好的图片画到指定区域
    painter.drawPixmap(target,currentFrame);

    //画气泡
    if(!greetingText_.isEmpty()){
        QRect bubbleRect(20,2,140,26);
        painter.setRenderHint(QPainter::Antialiasing,true); //开启几何图形抗锯齿
        painter.setBrush(QColor(255,255,255,230)); //设置填充画刷
        painter.setPen(QColor(180,180,180,200)); //设置边框画笔
        painter.drawRoundedRect(bubbleRect,10,10); //画出圆角气泡，10分别为X/Y圆角半径
        painter.setPen(QColor(50,50,50)); //画笔换成深色
        painter.drawText(bubbleRect,Qt::AlignCenter,greetingText_); //写上问候语
    }
}

void PetWindow::contextMenuEvent(QContextMenuEvent *event){
    contextMenu_.exec(event->globalPos());
}

void PetWindow::setAlwaysOnTop(bool enabled){
    //检查窗口目前是否显示
    bool wasVisible = isVisible();
    //记录原位置
    QPoint oldPos = pos();

    setWindowFlag(Qt::WindowStaysOnTopHint,enabled);

    isOnTop_ = enabled;

    //如果窗口原本处于可见状态，则需重新显示，调用setWindowFlag(...)修改置顶后Qt会把窗口变成隐藏状态
    if(wasVisible){
        show();
    }
    move(oldPos); //恢复原逻辑位置，防止切换置顶后偏移或跳回主屏
    savePreferences();
}

void PetWindow::mousePressEvent(QMouseEvent *event){
    //不是左键直接返回
    if(event->button() != Qt::LeftButton){
        QWidget::mousePressEvent(event);
        return;
    }

    isPressed_ = true;
    isDragging_ = false;

    pressGlobalPos_ = event->globalPosition().toPoint();

    controller_.onPressed(); //防止偏移

    dragOffset_ = pressGlobalPos_ - pos(); //计算偏移量

    event->accept(); //表示事件处理完了不再向上传递
}

void PetWindow::mouseMoveEvent(QMouseEvent *event){
    //如果左键没按着
    if(!isPressed_ || !(event->buttons() & Qt::LeftButton)){
        QWidget::mouseMoveEvent(event);
        return;
    }

    QPoint currentGlobalPos = event->globalPosition().toPoint(); //移动中鼠标的全局坐标

    if(!isDragging_){
        if((currentGlobalPos - pressGlobalPos_).manhattanLength() >= QApplication::startDragDistance()){
            isDragging_ = true;
        }
        else {
            event->accept();
            return;
        }
    }

    move(currentGlobalPos - dragOffset_);

    event->accept();
}

void PetWindow::mouseReleaseEvent(QMouseEvent *event){
    if(!(event->button() == Qt::LeftButton && isPressed_)){
        QWidget::mouseReleaseEvent(event);
        return;
    }

    bool wasDragging = isDragging_;
    isDragging_ = false;
    isPressed_ = false;

    if(!wasDragging){
        showGreeting(QStringLiteral("你好呀~"));
    }
    else{
        QPoint releaseGlobalPos = event->globalPosition().toPoint(); //松手时鼠标指针的全局位置
        QPoint clampedPos = ScreenBounds::clampAfterDrag(pos(), size(), releaseGlobalPos, collectScreenSnapshots()); //经clampAfterDrag夹紧后的左上角合法坐标
        move(clampedPos);
        savePreferences();
    }
    controller_.onReleased();

    event->accept();
}

void PetWindow::showGreeting(const QString& text){
    greetingText_ = text;
    greetingTimer_.start(2000); //启动2秒倒计时
    update();
}

QList<ScreenInfo> PetWindow::collectScreenSnapshots() const{
    //获取主屏指针
    QScreen *primary = QGuiApplication::primaryScreen();

    QList<ScreenInfo> snapshots; //装快照
    for(QScreen *scr : QGuiApplication::screens()){
        //跳过空指针
        if(!scr)continue;

        ScreenInfo info;
        info.name = scr->name();
        info.availableGeometry = scr->availableGeometry();
        info.isPrimary = (scr == primary);
        snapshots.append(info);
    }

    return snapshots;
}

QRect PetWindow::currentScreenWorkArea() const{
    QScreen *scr = screen();
    //如果为空设置为主屏
    if(!scr){
        scr = QGuiApplication::primaryScreen();
    }
    //再次判断是否有效
    if(scr){
        return scr->availableGeometry();
    }
    return {};
}

void PetWindow::applyState(PetState state,bool forcePlay){
    PetClip targetClip;
    if(state == PetState::Walking){
        targetClip = PetClip::Walk;
    }
    else if(state == PetState::Sleeping){
        targetClip = PetClip::Sleep;
    }
    else{
        targetClip = PetClip::Idle;
    }

    if(forcePlay || framePlayer_.currentClip() != targetClip){
        framePlayer_.play(targetClip);
    }
}

void PetWindow::hidePet(){
    //如果电脑没有系统托盘则不允许隐藏
    if (!trayIcon_) return;

    //清理残留手势
    isPressed_ = false;
    isDragging_ = false;

    //通知控制中枢为不可见
    controller_.setVisible(false);
    framePlayer_.pause(); //停止重绘，不再占用CPU
    hide(); //隐藏窗口
}

void PetWindow::showPet(){
    applyState(controller_.state(), true);
    show();
    raise(); //把窗口提到同层最前面
    controller_.setVisible(true);
}

void PetWindow::recoverToPrimaryCenter(){
    //清理旧手势并中断旧行走
    isPressed_ = false;
    isDragging_ = false;
    controller_.onEnvironmentInterrupted();

    //移到主屏中央
    QRect primaryArea = ScreenBounds::primaryWorkArea(collectScreenSnapshots());
    if(primaryArea.isValid()){
        move(ScreenBounds::centerInWorkArea(size(),primaryArea));
    }
    savePreferences();

    //确保可见
    if(!isVisible()){
        showPet();
    }
    else{
        raise();
    }
}

void PetWindow::syncMenuActions(){
    //先设置可见性
    showHideAction_->setVisible(trayIcon_ != nullptr);
    //再刷新文字
    showHideAction_->setText(isVisible() ? QStringLiteral("隐藏桌宠") : QStringLiteral("显示桌宠"));

    stayOnTopAction_->setChecked(isOnTop_);
    autoWalkAction_->setChecked(controller_.isWalkEnabled());
    sleepToggleAction_->setText(controller_.state() == PetState::Sleeping ? QStringLiteral("唤醒") : QStringLiteral("睡觉"));
}

void PetWindow::setupMenuAndTray(){
    assistantAction_ = contextMenu_.addAction(QStringLiteral("番茄助手"));
    contextMenu_.addSeparator();
    showHideAction_ = contextMenu_.addAction(QStringLiteral("隐藏桌宠"));
    contextMenu_.addSeparator();
    recoverAction_ = contextMenu_.addAction(QStringLiteral("找回桌宠"));
    contextMenu_.addSeparator();
    stayOnTopAction_ = contextMenu_.addAction(QStringLiteral("置顶"));
    stayOnTopAction_->setCheckable(true);
    contextMenu_.addSeparator();
    autoWalkAction_ = contextMenu_.addAction(QStringLiteral("自动漫步"));
    autoWalkAction_->setCheckable(true);
    contextMenu_.addSeparator();
    sleepToggleAction_ = contextMenu_.addAction(QStringLiteral("睡觉"));
    contextMenu_.addSeparator();
    exitAction_ = contextMenu_.addAction(QStringLiteral("退出"));

    //连接菜单、六个按钮、番茄助手
    connect(&contextMenu_, &QMenu::aboutToShow, this, &PetWindow::syncMenuActions);
    connect(showHideAction_,&QAction::triggered,this,[this](){
        if(isVisible()){
            hidePet();
        }
        else{
            showPet();
        }
    });
    connect(recoverAction_,&QAction::triggered,this,[this](){recoverToPrimaryCenter();});
    connect(sleepToggleAction_,&QAction::triggered,this,[this](){
        if(controller_.state() == PetState::Sleeping){
            controller_.onWakeRequested();
        }
        else{
            controller_.onSleepRequested();
        }
    });
    connect(exitAction_,&QAction::triggered,this,[this](){
        if(trayIcon_){
            trayIcon_->hide();
        }
        QCoreApplication::quit();
    });
    connect(stayOnTopAction_,&QAction::triggered,this,[this](bool checked){setAlwaysOnTop(checked);});
    connect(autoWalkAction_,&QAction::triggered,this,[this](bool checked){
        controller_.setWalkEnabled(checked);
        savePreferences();
    });
    connect(assistantAction_,&QAction::triggered,this,&PetWindow::openAssistantRequested);

    //如果支持系统托盘，创建并显示QSystemTrayIcon
    if (QSystemTrayIcon::isSystemTrayAvailable()){
        QApplication::setQuitOnLastWindowClosed(false); //隐藏窗口后程序不退出
        trayIcon_ = new QSystemTrayIcon(this);
        //设置小黑图标与悬停提示
        trayIcon_->setIcon(QIcon(framePlayer_.currentFrame()));
        trayIcon_->setToolTip(QStringLiteral("QtPet - 小黑"));

        //挂上共享菜单
        trayIcon_->setContextMenu(&contextMenu_);

        //左键单击/双击唤回
        connect(trayIcon_,&QSystemTrayIcon::activated,this,[this](QSystemTrayIcon::ActivationReason reason){
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick){
                if(!isVisible()){
                    showPet();
                }
                else{
                    raise();
                }
            }
        });

        trayIcon_->show();
    }
    //状态同步
    syncMenuActions();
}

void PetWindow::connectScreenSignals(QScreen *scr){
    if(!scr)return;
    //把这块屏的工作区变化接到防抖函数上！
    connect(scr, &QScreen::availableGeometryChanged, this, &PetWindow::scheduleScreenTopologyRefresh, Qt::UniqueConnection);
}

void PetWindow::scheduleScreenTopologyRefresh(){
    screenRefreshTimer_.start(50);
}

void PetWindow::handleScreenTopologyChanged(){
    //清理残留手势
    isPressed_ = false;
    isDragging_ = false;

    //中断旧行走
    controller_.onEnvironmentInterrupted();

    //重取快照并夹紧/找回
    QPoint safePos = ScreenBounds::restoreTopLeft(pos(), size(), collectScreenSnapshots());
    if(safePos != pos()){
        move(safePos);
    }
}

void PetWindow::setupScreenListeners(){
    screenRefreshTimer_.setSingleShot(true);

    //连防抖闹钟到期
    connect(&screenRefreshTimer_,&QTimer::timeout,this,&PetWindow::handleScreenTopologyChanged);
    //连“拔掉屏幕”
    connect(qGuiApp,&QGuiApplication::screenRemoved,this,&PetWindow::scheduleScreenTopologyRefresh);
    //连主屏切换
    connect(qGuiApp,&QGuiApplication::primaryScreenChanged,this,&PetWindow::scheduleScreenTopologyRefresh);
    //连新插入副屏
    connect(qGuiApp,&QGuiApplication::screenAdded,this,[this](QScreen *scr){
        connectScreenSignals(scr); //把刚插进来的新显示器也纳入工作区变化监听
        scheduleScreenTopologyRefresh();
    });

    //给开机时已有的每块屏幕绑上信号
    for(QScreen *scr : QGuiApplication::screens()){
        connectScreenSignals(scr);
    }
}

void PetWindow::savePreferences() const{
    PetPreferences prefs;
    prefs.alwaysOnTop = isOnTop_;
    prefs.walkEnabled = controller_.isWalkEnabled();
    prefs.hasLastPos = true;
    prefs.lastPos = pos();

    //取当前屏幕名
    QScreen *scr = screen();
    if(!scr){
        scr = QGuiApplication::primaryScreen();
    }
    if(scr)prefs.lastScreenName = scr->name();
    preferences_.save(prefs);
}

void PetWindow::handleAssistantReminder(const QString& message){
    //转告行为状态机
    controller_.onAssistantReminder();

    //仅可见时头顶冒气泡
    if(isVisible()){
        showGreeting(message);
    }

    //发系统托盘通知
    //托盘存在且操作系统支持气泡通知
    if(trayIcon_ && QSystemTrayIcon::supportsMessages()){
        trayIcon_->showMessage(QStringLiteral("QtPet 番茄助手"), message, QSystemTrayIcon::Information, 4000);
    }
}








































