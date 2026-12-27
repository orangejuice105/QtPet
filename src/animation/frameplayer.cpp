#include "frameplayer.h"
#include "assets/characterpackloader.h"
#include <QImageReader>
#include <QImage>
#include <algorithm>

namespace {
    int findVisibleBottomY(const QImage& image){
        if(image.isNull() || image.width() <= 0 || image.height() <= 0){
            return -1;
        }
        //如果加载的是没有透明通道的图片
        if(!image.hasAlphaChannel()){
            return image.height() - 1;
        }

        //自底向上扫描定底部高度
        for(int y = image.height() - 1;y >= 0;y--){
            for(int x = 0;x < image.width();x++){
                //遇到非透明部分时
                if(image.pixelColor(x,y).alpha() > 0){
                    return y;
                }
            }
        }

        //没扫描到说明整张图透明
        return -1;
    }

    // 兼容 Qt 6.9+ 的 flipped() 与 Qt 6.5~6.8 的 mirrored()，避免跨版本编译差异
    QImage flipHorizontally(const QImage& image){
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        return image.flipped(Qt::Horizontal);
#else
        return image.mirrored(true, false);
#endif
    }
}

FramePlayer::FramePlayer(QObject *parent) : QObject(parent){
    frameTimer_.setSingleShot(true); //开启单次触发模式
    connect(&frameTimer_,&QTimer::timeout,this,&FramePlayer::advanceFrame); //把定时器到期和推进下一帧连起来
}

bool FramePlayer::loadClip(PetClip clip,const QString& resourcePath){
    QImageReader reader(resourcePath); //读图器
    ClipData clipData; //存解析出来的图和时长

    double maxFootRatio = 0.0; //最大脚底比例

    while(true){
        QImage frameImage = reader.read(); //读取当前帧并进行到下一帧
        //读取结束退出循环
        if(frameImage.isNull()){
            break;
        }
        //否则转成QPixmap并保存进frames
        else{
            //将解码得到的QImage转为适合屏幕高速绘制的QPixmap
            clipData.frames.append(QPixmap::fromImage(frameImage));
            clipData.mirroredFrames.append(QPixmap::fromImage(flipHorizontally(frameImage)));

            //计算最大脚底比例
            int visibleBottomY = findVisibleBottomY(frameImage);
            if(visibleBottomY >= 0){
                maxFootRatio = std::max(maxFootRatio,static_cast<double>(visibleBottomY + 1) / static_cast<double>(frameImage.height()));
            }

            int delayMs = reader.nextImageDelay(); //取出这一帧的停留毫秒数
            //读取帧间隔，对缺失或过小的异常值做下限兜底，防止高频重绘占满CPU
            if(delayMs < 20)delayMs = 100;
            clipData.delaysMs.append(delayMs);
        }
    }


    //校验解码帧非空；失败时直接返回，不覆盖已有有效片段
    if(clipData.frames.isEmpty()){
        return false;
    }

    if(maxFootRatio > 0){
        clipData.footAnchorRatio = maxFootRatio;
    }
    //存入QMap字典
    clips_.insert(clip,clipData);
    return true;
}

bool FramePlayer::replaceClips(const CharacterPack& pack){
    // 将统一值结构 CharacterClipFrames 转为屏幕绘制所需的 QPixmap 缓存
    auto buildClipData = [](const CharacterClipFrames& src, bool generateMirrored) -> ClipData {
        ClipData data;
        data.loop = src.loop;
        double maxFootRatio = 0.0;

        for(int i = 0; i < src.frames.size(); ++i){
            const QImage& frameImage = src.frames.at(i);
            if(frameImage.isNull()){
                continue;
            }
            data.frames.append(QPixmap::fromImage(frameImage));
            if(generateMirrored){
                data.mirroredFrames.append(QPixmap::fromImage(flipHorizontally(frameImage)));
            }

            const int visibleBottomY = findVisibleBottomY(frameImage);
            if(visibleBottomY >= 0){
                maxFootRatio = std::max(
                    maxFootRatio,
                    static_cast<double>(visibleBottomY + 1) / static_cast<double>(frameImage.height()));
            }

            int delayMs = (i < src.delaysMs.size()) ? src.delaysMs.at(i) : 100;
            if(delayMs < 20){
                delayMs = 100;
            }
            data.delaysMs.append(delayMs);
        }

        if(maxFootRatio > 0.0){
            data.footAnchorRatio = maxFootRatio;
        }
        return data;
    };

    ClipData idleData = buildClipData(pack.idle, pack.allowMirror);
    if(idleData.frames.isEmpty()){
        // 候选包无合法待机帧时拒绝替换，保留旧动画不受破坏
        return false;
    }

    ClipData walkData = buildClipData(pack.walk, pack.allowMirror);
    if(walkData.frames.isEmpty()){
        walkData = idleData;
    }

    ClipData sleepData = buildClipData(pack.sleep, pack.allowMirror);
    if(sleepData.frames.isEmpty()){
        sleepData = idleData;
    }

    QMap<PetClip, ClipData> newClips;
    newClips.insert(PetClip::Idle, idleData);
    newClips.insert(PetClip::Walk, walkData);
    newClips.insert(PetClip::Sleep, sleepData);

    // 一次性原子切换：停旧表、换新表、重置帧下标（是否恢复播放由调用方按可见状态决定）
    frameTimer_.stop();
    clips_.swap(newClips);
    allowMirror_ = pack.allowMirror;
    if(!allowMirror_){
        isMirrored_ = false;
    }
    currentFrameIndex_ = 0;
    return true;
}

bool FramePlayer::hasValidFrames() const{
    auto it = clips_.constFind(PetClip::Idle);
    return it != clips_.constEnd() && !it->frames.isEmpty();
}

// 返回当前激活片段的当前帧；若片段未加载或帧索引越界，返回空 QPixmap
QPixmap FramePlayer::currentFrame() const{
    // 使用常量迭代器只读查找当前片段，满足 const 约束并避免二次查表
    auto it = clips_.constFind(currentClip_);
    if(it == clips_.constEnd()){
        return {}; // 查找未命中：目标动作片段尚未加载
    }

    const bool useMirrored = allowMirror_ && isMirrored_ && !it->mirroredFrames.isEmpty();
    const QList<QPixmap>& activeFrames = useMirrored ? it->mirroredFrames : it->frames;

    // 边界检查（0 基索引，合法范围为 [0, size - 1]），防止容器越界访问
    if(currentFrameIndex_ < 0 || currentFrameIndex_ >= activeFrames.size()){
        return {};
    }
    return activeFrames[currentFrameIndex_];
}

void FramePlayer::play(PetClip clip){
    auto it = clips_.constFind(clip);
    //如果未查找到动画片段
    if(it == clips_.constEnd() || it->frames.isEmpty()){
        return;
    }

    //先停旧片段
    frameTimer_.stop();
    //切换为新片段
    currentClip_ = clip;
    currentFrameIndex_ = 0; //从第0帧开始播

    //如果帧数大于1则提前准备
    if(it->frames.size() > 1){
        frameTimer_.start(it->delaysMs[currentFrameIndex_]);
    }

    emit frameChanged(); //发出信号通知外面立刻画新片段第0帧
}

void FramePlayer::advanceFrame(){
    auto it = clips_.constFind(currentClip_);
    //防御性校验：片段无效或不足两帧时停止调度，同时防止下方取模除零
    if(it == clips_.constEnd() || it->frames.size() <= 1){
        frameTimer_.stop();
        return;
    }

    // 非循环动作播至最后一帧后自动停表
    if(!it->loop && currentFrameIndex_ + 1 >= it->frames.size()){
        frameTimer_.stop();
        return;
    }

    currentFrameIndex_ = (currentFrameIndex_ + 1)%it->frames.size(); //取模推进下标循环

    frameTimer_.start(it->delaysMs[currentFrameIndex_]);

    emit frameChanged();
}

void FramePlayer::pause(){
    frameTimer_.stop();
}

PetClip FramePlayer::currentClip() const{
    return currentClip_;
}

double FramePlayer::currentFootAnchorRatio() const{
    auto it = clips_.constFind(currentClip_);
    if(it != clips_.constEnd()){
        return it->footAnchorRatio;
    }
    return 1.0;
}

bool FramePlayer::isMirrored() const{
    return isMirrored_;
}

void FramePlayer::setMirrored(bool mirrored){
    const bool effectiveMirrored = allowMirror_ && mirrored;
    //方向没变不重绘
    if (isMirrored_ == effectiveMirrored) return;

    isMirrored_ = effectiveMirrored;
    emit frameChanged();
}




