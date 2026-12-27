#ifndef CHARACTERPACKLOADER_H
#define CHARACTERPACKLOADER_H

#include <QImage>
#include <QList>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>

//单段动作帧集合（内置 GIF 与外部 PNG 序列统一收敛为同一种值结构）
struct CharacterClipFrames{
    QList<QImage> frames; //已解码的 ARGB32/RGBA 帧图像序列
    QList<int> delaysMs; //与 frames 一一对应的每帧播放间隔（毫秒）
    bool loop = true; //是否循环播放
};

//完整已校验并加载的角色包数据
struct CharacterPack{
    QString id; //稳定唯一包 ID（如 "xiaohei"、"bocchi"）
    QString name; //展示在菜单里的角色名称（如 "罗小黑"、"波奇酱"）
    QSize canvasSize; //角色逻辑画布上限尺寸（宽高均为正）
    QPoint footAnchor; //逻辑画布内的脚底锚点（左上为原点，用于换包原地对齐）
    bool defaultFacingLeft = true; //素材默认是否朝左（行走向右时决定是否镜像）
    bool allowMirror = true; //是否允许水平镜像（false 时按原朝向播放）
    bool isBuiltIn = false; //是否内置默认角色包
    QString sourceDir; //外部包根目录路径（内置包为空）

    CharacterClipFrames idle; //必需动作：待机（至少含 1 张可解码帧）
    CharacterClipFrames walk; //可选动作：行走（缺失或坏帧时整段回退为 idle）
    CharacterClipFrames sleep; //可选动作：睡觉（缺失或坏帧时整段回退为 idle）

    qint64 decodedBytes = 0; //累计已解码像素字节数（便于监控与预算断言）
    QStringList warnings; //可选动作降级告警列表（含具体动作名与文件名）
};

//扫描角色目录时返回的轻量条目（不解码图片，用于快速构建菜单与查重）
struct CharacterPackEntry{
    QString id; //角色包唯一 ID
    QString name; //角色包显示名
    QString packDir; //外部角色包目录（内置包为空）
    bool isBuiltIn = false; //是否内置包
};

//扫描所有候选角色目录的结果
struct CharacterScanResult{
    QList<CharacterPackEntry> entries; //全部合法可切换的角色包条目
    QStringList errors; //同 ID 冲突、坏 manifest 等可定位错误说明
};

//加载单个角色包的最终结果
struct CharacterLoadResult{
    bool ok = false; //true 表示校验与解码全部通过
    CharacterPack pack; //加载成功的完整角色包
    QString error; //失败时的具体可定位错误说明
};

//配置驱动角色包加载器（仅依赖 Qt::Core 与 Qt::Gui 的 QImage，可脱离 GUI 单元测试）
class CharacterPackLoader{
public:
    static constexpr int kSupportedManifestVersion = 1; //当前支持的 manifest 主版本号
    static constexpr int kMinFps = 1; //允许的最小帧率
    static constexpr int kMaxFps = 30; //允许的最大帧率
    static constexpr int kMaxFrameDimension = 1024; //单帧允许的最大单边像素数
    static constexpr int kMaxFramesPerPack = 128; //单个角色包允许的最大总帧数
    static constexpr qint64 kMaxDecodedBytes = 64LL * 1024 * 1024; //整包累计解码内存上限（64 MiB）

    static QString builtInPackId(); //返回内置默认角色包 ID（"xiaohei"）
    static QStringList defaultSearchRoots(); //返回默认扫描的外部 pets 目录列表
    static CharacterScanResult scanPacks(const QStringList& searchRoots); //扫描内置包与外部目录，检测同 ID 冲突
    static CharacterLoadResult loadBuiltInPack(); //加载内置罗小黑角色包
    static CharacterLoadResult loadFromDirectory(const QString& packDir); //校验并加载外部角色包目录

private:
    static bool isValidPackId(const QString& id); //校验包 ID 合法性（非空、仅含安全字符）
    //严格校验相对路径位于包根目录内且指向非符号链接/非联接的本地普通 PNG
    static bool resolveSafePngPath(const QString& packRootCanonical,
                                   const QString& relativePath,
                                   QString* outAbsolutePath,
                                   QString* outError);
};

#endif // CHARACTERPACKLOADER_H
