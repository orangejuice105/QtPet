#ifndef FRAMEPLAYER_H
#define FRAMEPLAYER_H

#include <QObject>
#include <QList>
#include <QMap>
#include <QPixmap>
#include <QString>
#include <QTimer>

struct CharacterPack;

//动作片段类型
enum class PetClip{
    Idle,
    Walk,
    Sleep
};

//单段动画数据
struct ClipData{
    QList<QPixmap> frames; //解出来的所有帧图片
    QList<int> delaysMs; //每帧对应的停留毫秒数
    double footAnchorRatio = 1.0; //归一化脚底锚点比例(默认1.0)
    QList<QPixmap> mirroredFrames; //预生成的水平镜像帧缓存
    bool loop = true; //是否循环播放
};

class FramePlayer : public QObject
{
    Q_OBJECT
public:
    explicit FramePlayer(QObject *parent = nullptr);

    bool loadClip(PetClip clip,const QString& resourcePath); //加载一段GIF动画
    bool replaceClips(const CharacterPack& pack); //原子替换为已校验的角色包动作集合
    bool hasValidFrames() const; //当前是否持有至少一个可绘制的待机动作帧
    QPixmap currentFrame() const; //获取当前这一帧画面
    double currentFootAnchorRatio() const; //查询当前激活片段的脚底锚点比例

    void play(PetClip clip); //切换并播指定动作片段
    void pause(); //暂停播放
    PetClip currentClip() const; //查询当前正在播哪个动作

    void setMirrored(bool mirrored); //设置是否水平镜像
    bool isMirrored() const; //查询当前是否镜像
signals:
    void frameChanged(); //当前帧已变化通知信号

private:
    QMap<PetClip,ClipData> clips_; //按动作类型存放所有动画包的字典表
    PetClip currentClip_ = PetClip::Idle; //当前正在播放的动作
    int currentFrameIndex_ = 0; //当前播到第几帧

    QTimer frameTimer_; //全类唯一的帧调度计时器
    void advanceFrame(); //定时器到期时推进到下一帧

    bool isMirrored_ = false;
    bool allowMirror_ = true; //是否允许当前角色水平镜像
};

#endif // FRAMEPLAYER_H
