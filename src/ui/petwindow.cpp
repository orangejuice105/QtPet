#include "petwindow.h"

#include <QApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QIcon>
#include <QMessageBox>
#include <QPainter>
#include <QScreen>
#include <algorithm>

namespace {

constexpr int kMinWindowWidth = 180;
constexpr int kMinWindowHeight = 180;
constexpr int kHorizontalPadding = 20;
constexpr int kCanvasTopMargin = 36;
constexpr int kCanvasBottomMargin = 24;

// 当极端情况下连内置角色都无法解码时，生成一个可视化的托盘占位图标
QIcon makeFallbackTrayIcon(){
    QPixmap pix(32, 32);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(QColor(80, 140, 220));
    p.setPen(QColor(40, 80, 150));
    p.drawRoundedRect(4, 4, 24, 24, 8, 8);
    p.setPen(Qt::white);
    p.drawText(pix.rect(), Qt::AlignCenter, QStringLiteral("P"));
    return QIcon(pix);
}

} // namespace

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
    setFixedSize(kMinWindowWidth, kMinWindowHeight); //设置默认窗口尺寸

    connect(&framePlayer_,&FramePlayer::frameChanged,this,[this](){update();});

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

    //接上 controller_ 的 4 条信号线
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
        //根据角色包声明的默认朝向与镜像开关决定是否水平翻转
        const bool needMirror = allowMirror_ && (facingLeft != defaultFacingLeft_);
        framePlayer_.setMirrored(needMirror);
        walkAnimation_.setStartValue(pos());
        walkAnimation_.setEndValue(targetPos);
        walkAnimation_.setDuration(durationMs);
        walkAnimation_.start();
    });

    //按偏好加载角色包（先确定窗口尺寸，再恢复窗口位置）
    initializeCharacterPack(savedPrefs.selectedCharacterId);

    controller_.setWalkEnabled(savedPrefs.walkEnabled);
    const QList<ScreenInfo> snapshots = collectScreenSnapshots();
    //如果有偏好记录则恢复上次落位，否则落位到主屏正中央
    if(savedPrefs.hasLastPos){
        move(ScreenBounds::restoreTopLeft(savedPrefs.lastPos, size(), snapshots, savedPrefs.lastScreenName));
    }
    else{
        QRect primaryArea = ScreenBounds::primaryWorkArea(snapshots); //主屏可用工作区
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

void PetWindow::computeWindowGeometry(const QSize& canvasSize,
                                      const QPoint& packFootAnchor,
                                      QSize* outWindowSize,
                                      QPoint* outWindowFootAnchor) const{
    const int safeCanvasW = std::max(1, canvasSize.width());
    const int safeCanvasH = std::max(1, canvasSize.height());
    const int winW = std::max(kMinWindowWidth, safeCanvasW + kHorizontalPadding * 2);
    const int winH = std::max(kMinWindowHeight, safeCanvasH + kCanvasTopMargin + kCanvasBottomMargin);
    const int canvasOriginX = (winW - safeCanvasW) / 2;
    const int canvasOriginY = kCanvasTopMargin;

    if(outWindowSize){
        *outWindowSize = QSize(winW, winH);
    }
    if(outWindowFootAnchor){
        *outWindowFootAnchor = QPoint(canvasOriginX + packFootAnchor.x(),
                                      canvasOriginY + packFootAnchor.y());
    }
}

void PetWindow::initializeCharacterPack(const QString& preferredCharacterId){
    const CharacterScanResult scan = CharacterPackLoader::scanPacks(CharacterPackLoader::defaultSearchRoots());
    scannedPacks_ = scan.entries;
    lastScanErrors_ = scan.errors;
    for(const QString& err : lastScanErrors_){
        qWarning() << "[QtPet][CharacterPackScan]" << err;
    }

    const QString targetId = preferredCharacterId.trimmed().isEmpty()
                                 ? CharacterPackLoader::builtInPackId()
                                 : preferredCharacterId.trimmed();

    CharacterLoadResult loadResult;
    if(targetId.compare(CharacterPackLoader::builtInPackId(), Qt::CaseInsensitive) == 0){
        loadResult = CharacterPackLoader::loadBuiltInPack();
    }
    else{
        QString matchedDir;
        for(const CharacterPackEntry& entry : scannedPacks_){
            if(!entry.isBuiltIn && entry.id.compare(targetId, Qt::CaseInsensitive) == 0){
                matchedDir = entry.packDir;
                break;
            }
        }
        if(!matchedDir.isEmpty()){
            loadResult = CharacterPackLoader::loadFromDirectory(matchedDir);
        }
        else{
            loadResult.ok = false;
            loadResult.error = QStringLiteral("启动时未找到上次保存的角色包：%1").arg(targetId);
        }
    }

    //若目标角色包不存在或损坏，自动回退内置默认角色
    if(!loadResult.ok){
        qWarning() << "[QtPet][CharacterPackStartup]" << loadResult.error;
        if(targetId.compare(CharacterPackLoader::builtInPackId(), Qt::CaseInsensitive) != 0){
            loadResult = CharacterPackLoader::loadBuiltInPack();
        }
    }

    if(loadResult.ok && applyCharacterPack(loadResult.pack, false, false)){
        for(const QString& warn : loadResult.pack.warnings){
            qWarning() << "[QtPet][CharacterPackWarning]" << warn;
        }
        return;
    }

    //极端兜底：连内置资源都损坏时进入可见可拖动的占位图形模式，绝不崩溃或留下隐形窗口
    qWarning() << "[QtPet][CharacterPackStartup] 内置默认角色包加载失败，启用安全占位模式：" << loadResult.error;
    currentCharacterId_ = CharacterPackLoader::builtInPackId();
    currentCharacterName_ = QStringLiteral("占位桌宠");
    petCanvasSize_ = QSize(120, 120);
    QSize fallbackWinSize;
    computeWindowGeometry(petCanvasSize_, QPoint(60, 114), &fallbackWinSize, &footAnchor_);
    setFixedSize(fallbackWinSize);
    trayIconPixmap_ = QPixmap();
}

bool PetWindow::applyCharacterPack(const CharacterPack& pack, bool persistSelection, bool alignFoot){
    //换包前先记录原脚底全局坐标，确保不同画布尺寸原地脚底对齐
    const QPoint oldGlobalFoot = pos() + footAnchor_;

    //停止进行中的行走并清理状态机行走状态（Sleeping 会被完整保留）
    currentAnimWalkId_ = 0;
    walkAnimation_.stop();
    controller_.onEnvironmentInterrupted();

    //先原子替换帧播放器素材；若失败直接返回，不改动当前窗口尺寸与角色元信息
    if(!framePlayer_.replaceClips(pack)){
        return false;
    }

    currentCharacterId_ = pack.id;
    currentCharacterName_ = pack.name;
    petCanvasSize_ = pack.canvasSize;
    defaultFacingLeft_ = pack.defaultFacingLeft;
    allowMirror_ = pack.allowMirror;
    framePlayer_.setMirrored(false);

    QSize newWinSize;
    QPoint newFootAnchor;
    computeWindowGeometry(pack.canvasSize, pack.footAnchor, &newWinSize, &newFootAnchor);
    footAnchor_ = newFootAnchor;
    setFixedSize(newWinSize);

    if(!pack.idle.frames.isEmpty()){
        trayIconPixmap_ = QPixmap::fromImage(pack.idle.frames.first());
    }
    else{
        trayIconPixmap_ = QPixmap();
    }

    //运行时换包：按脚底锚点原地对齐，并夹紧到当前屏幕工作区避免边缘越界
    if(alignFoot){
        const QPoint desiredTopLeft = oldGlobalFoot - footAnchor_;
        const QRect workArea = currentScreenWorkArea();
        if(workArea.isValid()){
            move(ScreenBounds::clampTopLeft(desiredTopLeft, size(), workArea));
        }
        else{
            move(desiredTopLeft);
        }
    }

    //保持隐藏状态不被意外唤醒：隐藏期间维持 FramePlayer 暂停（0 帧刷新）
    if(controller_.isVisible()){
        applyState(controller_.state(), true);
        update();
    }
    else{
        framePlayer_.pause();
    }

    updateTrayAppearance();

    if(persistSelection){
        savePreferences();
    }
    return true;
}

void PetWindow::requestCharacterSwitch(const QString& characterId){
    const QString targetId = characterId.trimmed();
    if(targetId.isEmpty()){
        return;
    }

    //若当前正处于左键按住/拖动（Held），记录最新一次切换请求，待松手后再执行
    if(controller_.state() == PetState::Held){
        pendingCharacterId_ = targetId;
        return;
    }

    //已经是当前生效角色且画面正常，无需重复解码
    if(framePlayer_.hasValidFrames()
        && targetId.compare(currentCharacterId_, Qt::CaseInsensitive) == 0){
        return;
    }

    //先完整扫描、校验并解码到临时候选对象，失败绝不污染当前角色与偏好
    CharacterLoadResult loadResult;
    if(targetId.compare(CharacterPackLoader::builtInPackId(), Qt::CaseInsensitive) == 0){
        loadResult = CharacterPackLoader::loadBuiltInPack();
    }
    else{
        const CharacterScanResult scan = CharacterPackLoader::scanPacks(CharacterPackLoader::defaultSearchRoots());
        scannedPacks_ = scan.entries;
        lastScanErrors_ = scan.errors;

        QString matchedDir;
        for(const CharacterPackEntry& entry : scannedPacks_){
            if(!entry.isBuiltIn && entry.id.compare(targetId, Qt::CaseInsensitive) == 0){
                matchedDir = entry.packDir;
                break;
            }
        }
        if(matchedDir.isEmpty()){
            loadResult.ok = false;
            loadResult.error = QStringLiteral("未找到角色包「%1」，请检查目录或 manifest.json 是否存在冲突/损坏。").arg(targetId);
        }
        else{
            loadResult = CharacterPackLoader::loadFromDirectory(matchedDir);
        }
    }

    if(!loadResult.ok){
        qWarning() << "[QtPet][CharacterSwitchFailed]" << loadResult.error;
        QMessageBox::warning(
            nullptr,
            QStringLiteral("切换角色失败"),
            QStringLiteral("已保持当前角色「%1」不变。\n\n原因：%2")
                .arg(currentCharacterName_, loadResult.error));
        return;
    }

    if(!applyCharacterPack(loadResult.pack, true, true)){
        QMessageBox::warning(
            nullptr,
            QStringLiteral("切换角色失败"),
            QStringLiteral("角色帧缓存构建失败，已保持当前角色「%1」不变。").arg(currentCharacterName_));
        return;
    }

    if(!loadResult.pack.warnings.isEmpty()){
        for(const QString& warn : loadResult.pack.warnings){
            qWarning() << "[QtPet][CharacterPackWarning]" << warn;
        }
        if(controller_.isVisible()){
            showGreeting(QStringLiteral("%1（部分降级）").arg(currentCharacterName_));
        }
        if(trayIcon_ && QSystemTrayIcon::supportsMessages()){
            trayIcon_->showMessage(
                QStringLiteral("角色已切换（含动作降级）"),
                loadResult.pack.warnings.join(QStringLiteral("\n")),
                QSystemTrayIcon::Warning,
                5000);
        }
    }
    else if(controller_.isVisible()){
        showGreeting(QStringLiteral("我是%1~").arg(currentCharacterName_));
    }
}

void PetWindow::flushPendingCharacterSwitch(){
    if(pendingCharacterId_.isEmpty() || controller_.state() == PetState::Held){
        return;
    }
    const QString nextId = pendingCharacterId_;
    pendingCharacterId_.clear();
    requestCharacterSwitch(nextId);
}

void PetWindow::rebuildCharacterMenu(){
    if(!characterMenu_ || !characterActionGroup_){
        return;
    }

    const CharacterScanResult scan = CharacterPackLoader::scanPacks(CharacterPackLoader::defaultSearchRoots());
    scannedPacks_ = scan.entries;
    lastScanErrors_ = scan.errors;

    characterMenu_->clear();

    for(const CharacterPackEntry& entry : scannedPacks_){
        const QString label = entry.isBuiltIn
                                  ? QStringLiteral("%1（内置）").arg(entry.name)
                                  : entry.name;
        QAction* action = characterMenu_->addAction(label);
        action->setCheckable(true);
        action->setChecked(entry.id.compare(currentCharacterId_, Qt::CaseInsensitive) == 0);
        characterActionGroup_->addAction(action);

        const QString targetId = entry.id;
        connect(action, &QAction::triggered, this, [this, targetId](){
            requestCharacterSwitch(targetId);
        });
    }

    if(!lastScanErrors_.isEmpty()){
        characterMenu_->addSeparator();
        QAction* diagAction = characterMenu_->addAction(
            QStringLiteral("发现 %1 个异常角色包（查看详情）").arg(lastScanErrors_.size()));
        const QStringList errorsSnapshot = lastScanErrors_;
        connect(diagAction, &QAction::triggered, this, [errorsSnapshot](){
            QMessageBox::warning(
                nullptr,
                QStringLiteral("角色包扫描诊断"),
                errorsSnapshot.join(QStringLiteral("\n\n")));
        });
    }
}

void PetWindow::updateTrayAppearance(){
    if(!trayIcon_){
        return;
    }
    if(!trayIconPixmap_.isNull()){
        trayIcon_->setIcon(QIcon(trayIconPixmap_));
    }
    else{
        trayIcon_->setIcon(makeFallbackTrayIcon());
    }
    trayIcon_->setToolTip(QStringLiteral("QtPet - %1").arg(currentCharacterName_));
}

void PetWindow::paintEvent(QPaintEvent *){
    QPainter painter(this);

    //先将窗口区域清成全透明，防止上一帧留下残影
    painter.setCompositionMode(QPainter::CompositionMode_Source); //切换成覆盖模式
    painter.fillRect(rect(),Qt::transparent); //刷成全透明
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver); //切回正常叠加模式

    //取当前帧
    QPixmap currentFrame = framePlayer_.currentFrame();
    if(!currentFrame.isNull()){
        //保持纵横比缩放后的绘制尺寸
        QSize drawSize = currentFrame.size().scaled(petCanvasSize_,Qt::KeepAspectRatio);
        //目标矩形的左上角X：左右居中对齐脚底点
        int drawX = footAnchor_.x() - drawSize.width() / 2;

        double footAnchorRatio = framePlayer_.currentFootAnchorRatio(); //脚底比例
        int visibleFootOffsetY = qRound(drawSize.height() * footAnchorRatio); //缩放后从顶边到可见脚底的竖直距离

        //目标矩形的左上角Y：让图片刚好踩在脚底线上
        int drawY = footAnchor_.y() - visibleFootOffsetY;

        QRect target(drawX,drawY,drawSize.width(),drawSize.height());

        painter.setRenderHint(QPainter::SmoothPixmapTransform,true); //开启平滑缩放抗锯齿
        painter.drawPixmap(target,currentFrame);
    }
    else{
        //极端资产异常兜底：绘制可见可拖动占位图形，绝不留下隐形幽灵窗口
        const int boxW = std::min(96, petCanvasSize_.width());
        const int boxH = std::min(96, petCanvasSize_.height());
        QRect placeholderRect(footAnchor_.x() - boxW / 2, footAnchor_.y() - boxH, boxW, boxH);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(QColor(255, 245, 225, 235));
        painter.setPen(QPen(QColor(120, 100, 80), 2));
        painter.drawRoundedRect(placeholderRect, 20, 20);
        painter.setPen(QColor(60, 50, 40));
        painter.drawText(placeholderRect, Qt::AlignCenter, QStringLiteral("QtPet\n占位"));
    }

    //画气泡
    if(!greetingText_.isEmpty()){
        const int bubbleWidth = std::max(140, width() - 24);
        QRect bubbleRect((width() - bubbleWidth) / 2, 2, bubbleWidth, 26);
        painter.setRenderHint(QPainter::Antialiasing,true); //开启几何图形抗锯齿
        painter.setBrush(QColor(255,255,255,230)); //设置填充画刷
        painter.setPen(QColor(180,180,180,200)); //设置边框画笔
        painter.drawRoundedRect(bubbleRect,10,10); //画出圆角气泡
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

    controller_.onPressed(); //进入 Held 防止行走干扰拖动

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
    //拖动期间若收到了切换角色请求，待松手离开 Held 后再安全切换
    flushPendingCharacterSwitch();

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
    flushPendingCharacterSwitch();
}

void PetWindow::showPet(){
    controller_.setVisible(true);
    applyState(controller_.state(), true);
    show();
    raise(); //把窗口提到同层最前面
}

void PetWindow::recoverToPrimaryCenter(){
    //清理旧手势并中断旧行走
    isPressed_ = false;
    isDragging_ = false;
    controller_.onEnvironmentInterrupted();
    flushPendingCharacterSwitch();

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
    //刷新动态角色列表
    rebuildCharacterMenu();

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
    characterMenu_ = contextMenu_.addMenu(QStringLiteral("切换角色"));
    characterActionGroup_ = new QActionGroup(this);
    characterActionGroup_->setExclusive(true);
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

    //连接菜单与各按钮动作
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
        updateTrayAppearance();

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
    flushPendingCharacterSwitch();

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
    prefs.selectedCharacterId = currentCharacterId_;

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

    //发系统托盘通知（托盘存在且操作系统支持气泡通知）
    if(trayIcon_ && QSystemTrayIcon::supportsMessages()){
        trayIcon_->showMessage(QStringLiteral("QtPet 番茄助手"), message, QSystemTrayIcon::Information, 4000);
    }
}
