#include "characterpackloader.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QStandardPaths>
#include <cmath>
#include <limits>

namespace {

// 规范化路径用于比较：统一分隔符；Windows 下不区分大小写
QString normalizePathForCompare(const QString& path){
    QString normalized = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    normalized = normalized.toLower();
#endif
    return normalized;
}

// 严格校验 candidateCanonical 是否位于 rootCanonical 目录内部（防止 pack vs pack2 同前缀绕过）
bool isPathStrictlyInsideRoot(const QString& rootCanonical, const QString& candidateCanonical){
    if(rootCanonical.isEmpty() || candidateCanonical.isEmpty()){
        return false;
    }
    const QString normRoot = normalizePathForCompare(rootCanonical);
    const QString normCandidate = normalizePathForCompare(candidateCanonical);
    const QString prefix = normRoot.endsWith(QLatin1Char('/'))
                               ? normRoot
                               : (normRoot + QLatin1Char('/'));
    return normCandidate.startsWith(prefix) && normCandidate.size() > prefix.size();
}

// 检测符号链接、快捷方式以及 Windows NTFS 目录联接（junction）
bool isUnsafeLinkOrJunction(const QFileInfo& info){
    if(info.isSymLink() || info.isSymbolicLink() || info.isShortcut()){
        return true;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if(info.isJunction()){
        return true;
    }
#endif
    return false;
}

// 安全路径检查的三态结果：区分“路径越界/联接攻击”与“路径安全但文件缺失”
enum class SafePathStatus{
    ValidFile,   // 路径安全且目标普通 PNG 文件存在
    MissingFile, // 路径完全安全（无越界、无联接），但目标文件缺失
    UnsafePath   // 路径违反安全策略（越界、协议、盘符、联接/符号链接、非 PNG 或非常规文件）
};

SafePathStatus inspectSafePngPath(const QString& packRootCanonical,
                                  const QString& relativePath,
                                  QString* outAbsolutePath,
                                  QString* outError){
    if(outAbsolutePath){
        outAbsolutePath->clear();
    }
    if(outError){
        outError->clear();
    }

    if(packRootCanonical.isEmpty()){
        if(outError){
            *outError = QStringLiteral("角色包根目录无效");
        }
        return SafePathStatus::UnsafePath;
    }

    if(relativePath.isEmpty() || relativePath.trimmed().isEmpty()){
        if(outError){
            *outError = QStringLiteral("帧文件路径不能为空");
        }
        return SafePathStatus::UnsafePath;
    }

    // 禁止 NUL 与控制字符，禁止冒号（阻断盘符 C:、URL 协议 file://、Qt 资源 :/ 及 NTFS ADS）
    for(const QChar ch : relativePath){
        if(ch.unicode() < 0x20 || ch == QLatin1Char(':')){
            if(outError){
                *outError = QStringLiteral("帧路径包含非法字符或协议/盘符：%1").arg(relativePath);
            }
            return SafePathStatus::UnsafePath;
        }
    }

    // 禁止以斜杠/反斜杠开头（阻断根路径与 UNC 路径 \\server\share、//server/share）及任何绝对路径
    if(relativePath.startsWith(QLatin1Char('/'))
        || relativePath.startsWith(QLatin1Char('\\'))
        || QDir::isAbsolutePath(relativePath)
        || QFileInfo(relativePath).isAbsolute()){
        if(outError){
            *outError = QStringLiteral("禁止使用绝对路径或 UNC 路径：%1").arg(relativePath);
        }
        return SafePathStatus::UnsafePath;
    }

    // 仅允许 .png 扩展名且文件名主干非空
    if(!relativePath.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)){
        if(outError){
            *outError = QStringLiteral("仅支持本地 PNG 帧文件：%1").arg(relativePath);
        }
        return SafePathStatus::UnsafePath;
    }

    // 统一分隔符后拆段，禁止空段、"." 与 ".."
    const QString unified = QString(relativePath).replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QStringList segments = unified.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    if(segments.isEmpty()){
        if(outError){
            *outError = QStringLiteral("帧路径无效：%1").arg(relativePath);
        }
        return SafePathStatus::UnsafePath;
    }

    for(const QString& seg : segments){
        if(seg.isEmpty() || seg == QLatin1String(".") || seg == QLatin1String("..")){
            if(outError){
                *outError = QStringLiteral("禁止路径穿越或空路径段：%1").arg(relativePath);
            }
            return SafePathStatus::UnsafePath;
        }
    }

    const QString& fileName = segments.last();
    if(fileName.size() <= 4){ // 仅 ".png" 无文件名主干
        if(outError){
            *outError = QStringLiteral("PNG 文件名不合法：%1").arg(relativePath);
        }
        return SafePathStatus::UnsafePath;
    }

    // 逐级检查中间目录与最终文件，确保每一步都不经过符号链接或 Windows 目录联接（junction）
    const QString cleanRoot = QDir::cleanPath(QDir::fromNativeSeparators(packRootCanonical));
    QString currentPath = cleanRoot;
    for(int i = 0; i < segments.size(); ++i){
        currentPath = currentPath.endsWith(QLatin1Char('/'))
                          ? (currentPath + segments[i])
                          : (currentPath + QLatin1Char('/') + segments[i]);
        const QFileInfo segInfo(currentPath);

        // 先检测符号链接与联接（即使目标已断链也要直接拒绝）
        if(isUnsafeLinkOrJunction(segInfo)){
            if(outError){
                *outError = QStringLiteral("禁止通过符号链接或目录联接访问文件：%1").arg(relativePath);
            }
            return SafePathStatus::UnsafePath;
        }

        const bool isLast = (i == segments.size() - 1);
        if(!isLast){
            if(!segInfo.exists()){
                if(outError){
                    *outError = QStringLiteral("帧文件目录不存在：%1").arg(relativePath);
                }
                return SafePathStatus::MissingFile;
            }
            if(!segInfo.isDir()){
                if(outError){
                    *outError = QStringLiteral("中间路径不是有效目录：%1").arg(relativePath);
                }
                return SafePathStatus::UnsafePath;
            }
            const QString segCanonical = segInfo.canonicalFilePath();
            if(!isPathStrictlyInsideRoot(cleanRoot, segCanonical)){
                if(outError){
                    *outError = QStringLiteral("中间目录越出角色包根目录：%1").arg(relativePath);
                }
                return SafePathStatus::UnsafePath;
            }
        }
        else{
            if(!segInfo.exists()){
                if(outError){
                    *outError = QStringLiteral("帧文件不存在：%1").arg(relativePath);
                }
                return SafePathStatus::MissingFile;
            }
            if(!segInfo.isFile()){
                if(outError){
                    *outError = QStringLiteral("目标路径不是普通文件：%1").arg(relativePath);
                }
                return SafePathStatus::UnsafePath;
            }
            const QString fileCanonical = segInfo.canonicalFilePath();
            if(!isPathStrictlyInsideRoot(cleanRoot, fileCanonical)){
                if(outError){
                    *outError = QStringLiteral("帧文件规范路径越出角色包根目录：%1").arg(relativePath);
                }
                return SafePathStatus::UnsafePath;
            }
            if(outAbsolutePath){
                *outAbsolutePath = fileCanonical;
            }
            return SafePathStatus::ValidFile;
        }
    }

    return SafePathStatus::UnsafePath;
}

// 严格读取 JSON 整数字段（拒绝小数、字符串、布尔与缺失值）
bool readStrictInt(const QJsonObject& obj, const QString& key, int* outVal){
    if(!obj.contains(key)){
        return false;
    }
    const QJsonValue val = obj.value(key);
    if(!val.isDouble()){
        return false;
    }
    const double d = val.toDouble();
    if(!std::isfinite(d)
        || std::floor(d) != d
        || d < static_cast<double>(std::numeric_limits<int>::min())
        || d > static_cast<double>(std::numeric_limits<int>::max())){
        return false;
    }
    if(outVal){
        *outVal = static_cast<int>(d);
    }
    return true;
}

// 校验并读取外部包目录中的 manifest.json 根对象
bool loadManifestJson(const QString& packDir,
                      QString* outRootCanonical,
                      QJsonObject* outRootObj,
                      QString* outError){
    const QFileInfo dirInfo(packDir);
    if(!dirInfo.exists() || !dirInfo.isDir()){
        if(outError){
            *outError = QStringLiteral("角色包目录不存在：%1").arg(packDir);
        }
        return false;
    }
    if(isUnsafeLinkOrJunction(dirInfo)){
        if(outError){
            *outError = QStringLiteral("禁止加载符号链接或目录联接作为角色包目录：%1").arg(packDir);
        }
        return false;
    }

    const QString rootCanonical = dirInfo.canonicalFilePath();
    if(rootCanonical.isEmpty()){
        if(outError){
            *outError = QStringLiteral("无法解析角色包根目录规范路径：%1").arg(packDir);
        }
        return false;
    }

    const QString manifestPath = QDir(rootCanonical).filePath(QStringLiteral("manifest.json"));
    const QFileInfo manifestInfo(manifestPath);
    if(isUnsafeLinkOrJunction(manifestInfo)){
        if(outError){
            *outError = QStringLiteral("manifest.json 不得为符号链接或联接：%1").arg(manifestPath);
        }
        return false;
    }
    if(!manifestInfo.exists() || !manifestInfo.isFile()){
        if(outError){
            *outError = QStringLiteral("缺少 manifest.json：%1").arg(manifestPath);
        }
        return false;
    }
    const QString manifestCanonical = manifestInfo.canonicalFilePath();
    if(!isPathStrictlyInsideRoot(rootCanonical, manifestCanonical)){
        if(outError){
            *outError = QStringLiteral("manifest.json 规范路径越出包根目录：%1").arg(manifestPath);
        }
        return false;
    }

    QFile file(manifestCanonical);
    if(!file.open(QIODevice::ReadOnly)){
        if(outError){
            *outError = QStringLiteral("无法读取 manifest.json（%1）：%2").arg(manifestCanonical, file.errorString());
        }
        return false;
    }

    // manifest.json 体积防御上限（1 MiB），防止恶意超大 JSON 拖垮内存
    constexpr qint64 kMaxManifestBytes = 1024LL * 1024LL;
    if(file.size() > kMaxManifestBytes){
        if(outError){
            *outError = QStringLiteral("manifest.json 文件过大（超过 1 MiB）：%1").arg(manifestCanonical);
        }
        return false;
    }

    const QByteArray rawJson = file.readAll();
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(rawJson, &parseError);
    if(parseError.error != QJsonParseError::NoError || !doc.isObject()){
        if(outError){
            *outError = QStringLiteral("manifest.json 解析失败（%1，偏移 %2）：%3")
                            .arg(manifestCanonical)
                            .arg(parseError.offset)
                            .arg(parseError.error != QJsonParseError::NoError
                                     ? parseError.errorString()
                                     : QStringLiteral("根节点必须是 JSON 对象"));
        }
        return false;
    }

    if(outRootCanonical){
        *outRootCanonical = rootCanonical;
    }
    if(outRootObj){
        *outRootObj = doc.object();
    }
    return true;
}

// 轻量校验 manifest 头部信息（供 scanPacks 与 loadFromDirectory 复用）
bool parseManifestHeader(const QJsonObject& rootObj,
                         const QString& sourceHint,
                         QString* outId,
                         QString* outName,
                         QString* outError){
    int manifestVersion = 0;
    if(!readStrictInt(rootObj, QStringLiteral("manifestVersion"), &manifestVersion)){
        if(outError){
            *outError = QStringLiteral("%1：缺少或非法的 manifestVersion 字段").arg(sourceHint);
        }
        return false;
    }
    if(manifestVersion != CharacterPackLoader::kSupportedManifestVersion){
        if(outError){
            *outError = QStringLiteral("%1：不支持的 manifestVersion=%2（当前仅支持版本 %3）")
                            .arg(sourceHint)
                            .arg(manifestVersion)
                            .arg(CharacterPackLoader::kSupportedManifestVersion);
        }
        return false;
    }

    if(!rootObj.value(QStringLiteral("id")).isString()){
        if(outError){
            *outError = QStringLiteral("%1：缺少字符串类型的 id 字段").arg(sourceHint);
        }
        return false;
    }
    const QString id = rootObj.value(QStringLiteral("id")).toString();

    // 校验 id 合法性（非空、仅含安全字符）
    if(id.isEmpty() || id.size() > 64){
        if(outError){
            *outError = QStringLiteral("%1：id 长度不合法（须为 1~64 个字符）").arg(sourceHint);
        }
        return false;
    }
    for(const QChar ch : id){
        const bool okChar = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
                            || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
                            || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                            || ch == QLatin1Char('_')
                            || ch == QLatin1Char('-');
        if(!okChar){
            if(outError){
                *outError = QStringLiteral("%1：id 仅允许字母、数字、下划线与连字符：%2").arg(sourceHint, id);
            }
            return false;
        }
    }

    if(!rootObj.value(QStringLiteral("name")).isString()){
        if(outError){
            *outError = QStringLiteral("%1：缺少字符串类型的 name 字段").arg(sourceHint);
        }
        return false;
    }
    const QString name = rootObj.value(QStringLiteral("name")).toString().trimmed();
    if(name.isEmpty()){
        if(outError){
            *outError = QStringLiteral("%1：name 不能为空白字符串").arg(sourceHint);
        }
        return false;
    }

    if(outId){
        *outId = id;
    }
    if(outName){
        *outName = name;
    }
    return true;
}

// 从 Qt 资源 GIF 解码内置角色单段动作
bool loadBuiltInGifClip(const QString& resourcePath,
                        const QString& clipName,
                        int* inOutTotalFrames,
                        qint64* inOutTotalBytes,
                        CharacterClipFrames* outClip,
                        QString* outError){
    QImageReader reader(resourcePath);
    CharacterClipFrames clip;
    clip.loop = true;

    int clipFramesCount = 0;
    qint64 clipBytes = 0;

    while(true){
        QImage frame = reader.read();
        if(frame.isNull()){
            break;
        }
        if(*inOutTotalFrames + clipFramesCount + 1 > CharacterPackLoader::kMaxFramesPerPack){
            if(outError){
                *outError = QStringLiteral("内置动作 %1 总帧数超出上限（最多 %2 帧）")
                                .arg(clipName)
                                .arg(CharacterPackLoader::kMaxFramesPerPack);
            }
            return false;
        }
        if(frame.width() <= 0 || frame.height() <= 0
            || frame.width() > CharacterPackLoader::kMaxFrameDimension
            || frame.height() > CharacterPackLoader::kMaxFrameDimension){
            if(outError){
                *outError = QStringLiteral("内置动作 %1 单帧尺寸超出上限：%2x%3")
                                .arg(clipName)
                                .arg(frame.width())
                                .arg(frame.height());
            }
            return false;
        }
        const qint64 frameBytes = static_cast<qint64>(frame.width())
                                  * static_cast<qint64>(frame.height()) * 4LL;
        if(*inOutTotalBytes + clipBytes + frameBytes > CharacterPackLoader::kMaxDecodedBytes){
            if(outError){
                *outError = QStringLiteral("内置动作 %1 累计解码内存超出上限（64 MiB）").arg(clipName);
            }
            return false;
        }

        if(frame.format() != QImage::Format_ARGB32){
            frame = frame.convertToFormat(QImage::Format_ARGB32);
        }

        int delayMs = reader.nextImageDelay();
        if(delayMs < 20){
            delayMs = 100;
        }

        clip.frames.append(frame);
        clip.delaysMs.append(delayMs);
        ++clipFramesCount;
        clipBytes += frameBytes;
    }

    if(clip.frames.isEmpty()){
        if(outError){
            *outError = QStringLiteral("无法解码内置动作 %1（资源：%2）").arg(clipName, resourcePath);
        }
        return false;
    }

    *inOutTotalFrames += clipFramesCount;
    *inOutTotalBytes += clipBytes;
    *outClip = clip;
    return true;
}

// 外部角色包单段动作加载结果
struct ExternalClipLoadResult{
    enum class Outcome{
        Ok,
        FallbackToIdle,
        RejectPack
    };

    Outcome outcome = Outcome::RejectPack;
    CharacterClipFrames clip;
    QString message;
    int framesLoaded = 0;
    qint64 bytesLoaded = 0;
};

// 加载外部包中的单个动作片段（强制区分“安全/预算硬拒绝”与“可选动作缺失/坏帧降级”）
ExternalClipLoadResult loadExternalClip(const QString& packRootCanonical,
                                        const QJsonObject& clipsObj,
                                        const QString& clipName,
                                        bool required,
                                        int currentTotalFrames,
                                        qint64 currentTotalBytes){
    ExternalClipLoadResult res;
    const auto failOrFallback = [required](const QString& msg){
        ExternalClipLoadResult r;
        r.outcome = required ? ExternalClipLoadResult::Outcome::RejectPack
                             : ExternalClipLoadResult::Outcome::FallbackToIdle;
        r.message = msg;
        return r;
    };

    if(!clipsObj.contains(clipName)){
        return failOrFallback(QStringLiteral("动作 %1 未配置").arg(clipName));
    }

    const QJsonValue clipVal = clipsObj.value(clipName);
    if(!clipVal.isObject()){
        return failOrFallback(QStringLiteral("动作 %1 配置格式错误（须为对象）").arg(clipName));
    }
    const QJsonObject clipObj = clipVal.toObject();

    int fps = 0;
    if(!readStrictInt(clipObj, QStringLiteral("fps"), &fps)
        || fps < CharacterPackLoader::kMinFps
        || fps > CharacterPackLoader::kMaxFps){
        return failOrFallback(QStringLiteral("动作 %1 的 fps 非法（须为 %2~%3 之间的整数）")
                                  .arg(clipName)
                                  .arg(CharacterPackLoader::kMinFps)
                                  .arg(CharacterPackLoader::kMaxFps));
    }

    bool loop = true;
    if(clipObj.contains(QStringLiteral("loop"))){
        if(!clipObj.value(QStringLiteral("loop")).isBool()){
            return failOrFallback(QStringLiteral("动作 %1 的 loop 字段必须为布尔值").arg(clipName));
        }
        loop = clipObj.value(QStringLiteral("loop")).toBool();
    }

    if(!clipObj.value(QStringLiteral("frames")).isArray()){
        return failOrFallback(QStringLiteral("动作 %1 缺少 frames 数组").arg(clipName));
    }
    const QJsonArray framesArray = clipObj.value(QStringLiteral("frames")).toArray();
    if(framesArray.isEmpty()){
        return failOrFallback(QStringLiteral("动作 %1 的 frames 不能为空").arg(clipName));
    }

    // 第一阶段预扫描：优先拦截路径安全越界/联接与总帧数超限，防止坏帧提前降级掩盖安全漏洞
    struct PreparedFrame{
        QString relPath;
        QString absPath;
        SafePathStatus status = SafePathStatus::UnsafePath;
        QString pathError;
    };
    QList<PreparedFrame> preparedFrames;
    preparedFrames.reserve(framesArray.size());

    bool hasNonStringFrame = false;
    QString nonStringMessage;

    for(int i = 0; i < framesArray.size(); ++i){
        const QJsonValue itemVal = framesArray.at(i);
        if(!itemVal.isString()){
            hasNonStringFrame = true;
            if(nonStringMessage.isEmpty()){
                nonStringMessage = QStringLiteral("动作 %1 第 %2 帧路径不是字符串").arg(clipName).arg(i + 1);
            }
            continue;
        }
        PreparedFrame pf;
        pf.relPath = itemVal.toString();
        pf.status = inspectSafePngPath(packRootCanonical, pf.relPath, &pf.absPath, &pf.pathError);
        if(pf.status == SafePathStatus::UnsafePath){
            // 安全违规一律整包拒绝（即使发生在可选动作 walk/sleep 中）
            res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
            res.message = QStringLiteral("动作 %1 路径安全校验失败（%2）：%3")
                              .arg(clipName, pf.relPath, pf.pathError);
            return res;
        }
        preparedFrames.append(pf);
    }

    // 帧数预算硬拦截（整包累计不得超过 128 帧）
    if(currentTotalFrames + framesArray.size() > CharacterPackLoader::kMaxFramesPerPack){
        res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
        res.message = QStringLiteral("角色包总帧数超出预算上限（动作 %1 需 %2 帧，累计超过 %3 帧）")
                          .arg(clipName)
                          .arg(framesArray.size())
                          .arg(CharacterPackLoader::kMaxFramesPerPack);
        return res;
    }

    if(hasNonStringFrame){
        return failOrFallback(nonStringMessage);
    }

    // 第二阶段：先检缺失与解码前元数据预算，再安全解码 PNG 像素
    const int delayMs = qMax(20, qRound(1000.0 / static_cast<double>(fps)));
    CharacterClipFrames clip;
    clip.loop = loop;
    clip.frames.reserve(preparedFrames.size());
    clip.delaysMs.reserve(preparedFrames.size());

    QSize expectedFrameSize;
    int loadedFrames = 0;
    qint64 loadedBytes = 0;

    // 先检查是否含预算超限（即使前面有缺帧，也不放过后面存在的炸弹大图），再顺序解码
    for(const PreparedFrame& pf : preparedFrames){
        if(pf.status == SafePathStatus::MissingFile){
            continue;
        }
        QImageReader probe(pf.absPath);
        probe.setDecideFormatFromContent(true);
        const QSize probeSize = probe.size();
        if(probeSize.isValid()){
            if(probeSize.width() > CharacterPackLoader::kMaxFrameDimension
                || probeSize.height() > CharacterPackLoader::kMaxFrameDimension){
                res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
                res.message = QStringLiteral("动作 %1 帧 %2 尺寸 %3x%4 超出单边上限 %5px")
                                  .arg(clipName, pf.relPath)
                                  .arg(probeSize.width())
                                  .arg(probeSize.height())
                                  .arg(CharacterPackLoader::kMaxFrameDimension);
                return res;
            }
            const qint64 estBytes = static_cast<qint64>(probeSize.width())
                                    * static_cast<qint64>(probeSize.height()) * 4LL;
            if(currentTotalBytes + loadedBytes + estBytes > CharacterPackLoader::kMaxDecodedBytes){
                res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
                res.message = QStringLiteral("角色包累计解码内存超出 64 MiB 上限（动作 %1，帧 %2）")
                                  .arg(clipName, pf.relPath);
                return res;
            }
            loadedBytes += estBytes;
        }
    }

    // 重置统计并实际解码每一帧
    loadedBytes = 0;
    for(const PreparedFrame& pf : preparedFrames){
        if(pf.status == SafePathStatus::MissingFile){
            return failOrFallback(QStringLiteral("动作 %1 缺少帧文件：%2").arg(clipName, pf.relPath));
        }

        QImageReader reader(pf.absPath);
        reader.setDecideFormatFromContent(true);
        if(reader.format().compare(QByteArrayLiteral("png"), Qt::CaseInsensitive) != 0){
            return failOrFallback(QStringLiteral("动作 %1 帧文件不是有效 PNG：%2").arg(clipName, pf.relPath));
        }

        const QSize headerSize = reader.size();
        if(!headerSize.isValid() || headerSize.width() <= 0 || headerSize.height() <= 0){
            return failOrFallback(QStringLiteral("动作 %1 帧文件头损坏：%2").arg(clipName, pf.relPath));
        }
        if(headerSize.width() > CharacterPackLoader::kMaxFrameDimension
            || headerSize.height() > CharacterPackLoader::kMaxFrameDimension){
            res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
            res.message = QStringLiteral("动作 %1 帧 %2 尺寸 %3x%4 超出单边上限 %5px")
                              .arg(clipName, pf.relPath)
                              .arg(headerSize.width())
                              .arg(headerSize.height())
                              .arg(CharacterPackLoader::kMaxFrameDimension);
            return res;
        }
        const qint64 estBytes = static_cast<qint64>(headerSize.width())
                                * static_cast<qint64>(headerSize.height()) * 4LL;
        if(currentTotalBytes + loadedBytes + estBytes > CharacterPackLoader::kMaxDecodedBytes){
            res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
            res.message = QStringLiteral("角色包累计解码内存超出 64 MiB 上限（动作 %1，帧 %2）")
                              .arg(clipName, pf.relPath);
            return res;
        }

        QImage img = reader.read();
        if(img.isNull()){
            return failOrFallback(QStringLiteral("动作 %1 帧解码失败（%2）：%3")
                                      .arg(clipName, pf.relPath, reader.errorString()));
        }

        // 解码后再次核验真实宽高，防御畸形头信息欺骗
        if(img.width() > CharacterPackLoader::kMaxFrameDimension
            || img.height() > CharacterPackLoader::kMaxFrameDimension){
            res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
            res.message = QStringLiteral("动作 %1 帧 %2 解码后尺寸 %3x%4 超出单边上限 %5px")
                              .arg(clipName, pf.relPath)
                              .arg(img.width())
                              .arg(img.height())
                              .arg(CharacterPackLoader::kMaxFrameDimension);
            return res;
        }
        const qint64 actualBytes = static_cast<qint64>(img.width())
                                   * static_cast<qint64>(img.height()) * 4LL;
        if(currentTotalBytes + loadedBytes + actualBytes > CharacterPackLoader::kMaxDecodedBytes){
            res.outcome = ExternalClipLoadResult::Outcome::RejectPack;
            res.message = QStringLiteral("角色包解码后累计内存超出 64 MiB 上限（动作 %1，帧 %2）")
                              .arg(clipName, pf.relPath);
            return res;
        }

        // 同一动作片段内各帧尺寸必须保持一致
        if(!expectedFrameSize.isValid()){
            expectedFrameSize = img.size();
        }
        else if(img.size() != expectedFrameSize){
            return failOrFallback(QStringLiteral("动作 %1 帧 %2 尺寸（%3x%4）与首帧（%5x%6）不一致")
                                      .arg(clipName, pf.relPath)
                                      .arg(img.width())
                                      .arg(img.height())
                                      .arg(expectedFrameSize.width())
                                      .arg(expectedFrameSize.height()));
        }

        if(img.format() != QImage::Format_ARGB32){
            img = img.convertToFormat(QImage::Format_ARGB32);
        }

        clip.frames.append(img);
        clip.delaysMs.append(delayMs);
        ++loadedFrames;
        loadedBytes += actualBytes;
    }

    res.outcome = ExternalClipLoadResult::Outcome::Ok;
    res.clip = clip;
    res.framesLoaded = loadedFrames;
    res.bytesLoaded = loadedBytes;
    return res;
}

} // namespace

QString CharacterPackLoader::builtInPackId(){
    return QStringLiteral("xiaohei");
}

bool CharacterPackLoader::isValidPackId(const QString& id){
    if(id.isEmpty() || id.size() > 64){
        return false;
    }
    for(const QChar ch : id){
        const bool okChar = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
                            || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
                            || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                            || ch == QLatin1Char('_')
                            || ch == QLatin1Char('-');
        if(!okChar){
            return false;
        }
    }
    return true;
}

bool CharacterPackLoader::resolveSafePngPath(const QString& packRootCanonical,
                                             const QString& relativePath,
                                             QString* outAbsolutePath,
                                             QString* outError){
    return inspectSafePngPath(packRootCanonical, relativePath, outAbsolutePath, outError)
           == SafePathStatus::ValidFile;
}

QStringList CharacterPackLoader::defaultSearchRoots(){
    QStringList roots;
    QSet<QString> seenKeys;

    auto tryAddRoot = [&roots, &seenKeys](const QString& path, bool requireExists){
        if(path.isEmpty()){
            return;
        }
        const QFileInfo info(path);
        if(requireExists && (!info.exists() || !info.isDir())){
            return;
        }
        const QString resolved = info.exists()
                                     ? info.canonicalFilePath()
                                     : QDir::cleanPath(info.absoluteFilePath());
        if(resolved.isEmpty()){
            return;
        }
        const QString key = normalizePathForCompare(resolved);
        if(seenKeys.contains(key)){
            return;
        }
        seenKeys.insert(key);
        roots.append(resolved);
    };

    // 1. 用户本地数据目录（允许用户在任意发布版中自行投放外部角色包）
    const QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(!appDataDir.isEmpty()){
        tryAddRoot(QDir(appDataDir).filePath(QStringLiteral("pets")), false);
    }

    // 2. 可执行程序同级 pets 目录（随发布包一起分发外部角色包）
    const QString appDir = QCoreApplication::applicationDirPath();
    if(!appDir.isEmpty()){
        tryAddRoot(QDir(appDir).filePath(QStringLiteral("pets")), false);

        // 3. 开发构建期向上查找最多 4 层源码目录中的 pets/（兼容 Qt Creator 多层 build 目录）
        QDir probe(appDir);
        for(int depth = 0; depth < 4; ++depth){
            if(!probe.cdUp()){
                break;
            }
            tryAddRoot(probe.filePath(QStringLiteral("pets")), true);
        }
    }

    // 4. 当前工作目录及其父级（兜底命令行启动场景）
    QDir cwd = QDir::current();
    tryAddRoot(cwd.filePath(QStringLiteral("pets")), true);
    for(int depth = 0; depth < 2; ++depth){
        if(!cwd.cdUp()){
            break;
        }
        tryAddRoot(cwd.filePath(QStringLiteral("pets")), true);
    }

    return roots;
}

CharacterScanResult CharacterPackLoader::scanPacks(const QStringList& searchRoots){
    CharacterScanResult result;
    QMap<QString, QString> seenIds; // 小写 id -> 来源描述（防重名冲突）

    // 始终优先注册内置默认包（确保任何外部包无法劫持内置 ID）
    CharacterPackEntry builtInEntry;
    builtInEntry.id = builtInPackId();
    builtInEntry.name = QStringLiteral("罗小黑");
    builtInEntry.isBuiltIn = true;
    result.entries.append(builtInEntry);
    seenIds.insert(builtInEntry.id.toLower(), QStringLiteral("内置默认角色包"));

    QSet<QString> visitedRoots;
    for(const QString& rootPath : searchRoots){
        if(rootPath.isEmpty()){
            continue;
        }
        const QFileInfo rootInfo(rootPath);
        if(!rootInfo.exists() || !rootInfo.isDir()){
            continue;
        }
        const QString rootCanonical = rootInfo.canonicalFilePath();
        if(rootCanonical.isEmpty()){
            continue;
        }
        const QString rootKey = normalizePathForCompare(rootCanonical);
        if(visitedRoots.contains(rootKey)){
            continue;
        }
        visitedRoots.insert(rootKey);

        QDir rootDir(rootCanonical);
        const QFileInfoList subDirs = rootDir.entryInfoList(
            QDir::Dirs | QDir::NoDotAndDotDot,
            QDir::Name | QDir::IgnoreCase);

        for(const QFileInfo& subInfo : subDirs){
            const QString subPath = subInfo.absoluteFilePath();

            // 若子目录是符号链接或联接，直接记录安全告警并跳过
            if(isUnsafeLinkOrJunction(subInfo)){
                result.errors.append(
                    QStringLiteral("已跳过不安全的角色包目录（符号链接或联接）：%1").arg(subPath));
                continue;
            }

            // 仅把包含 manifest.json 的子目录视为候选角色包
            const QFileInfo manifestProbe(QDir(subPath).filePath(QStringLiteral("manifest.json")));
            if(!manifestProbe.exists() && !isUnsafeLinkOrJunction(manifestProbe)){
                continue;
            }

            QString packRootCanonical;
            QJsonObject rootObj;
            QString manifestErr;
            if(!loadManifestJson(subPath, &packRootCanonical, &rootObj, &manifestErr)){
                result.errors.append(manifestErr);
                continue;
            }

            QString id;
            QString name;
            QString headerErr;
            if(!parseManifestHeader(rootObj, packRootCanonical, &id, &name, &headerErr)){
                result.errors.append(headerErr);
                continue;
            }

            const QString idKey = id.toLower();
            if(seenIds.contains(idKey)){
                result.errors.append(
                    QStringLiteral("角色包 ID 冲突：%1（目录 %2 与已有来源 %3 重复，已忽略后者）")
                        .arg(id, packRootCanonical, seenIds.value(idKey)));
                continue;
            }

            seenIds.insert(idKey, packRootCanonical);
            CharacterPackEntry entry;
            entry.id = id;
            entry.name = name;
            entry.packDir = packRootCanonical;
            entry.isBuiltIn = false;
            result.entries.append(entry);
        }
    }

    return result;
}

CharacterLoadResult CharacterPackLoader::loadBuiltInPack(){
    CharacterLoadResult result;
    CharacterPack pack;
    pack.id = builtInPackId();
    pack.name = QStringLiteral("罗小黑");
    pack.canvasSize = QSize(120, 120);
    pack.footAnchor = QPoint(60, 114);
    pack.defaultFacingLeft = true;
    pack.allowMirror = true;
    pack.isBuiltIn = true;

    int totalFrames = 0;
    qint64 totalBytes = 0;
    QString err;

    // 必需动作：idle
    if(!loadBuiltInGifClip(QStringLiteral(":/pet/idle.gif"),
                           QStringLiteral("idle"),
                           &totalFrames,
                           &totalBytes,
                           &pack.idle,
                           &err)){
        result.ok = false;
        result.error = err;
        return result;
    }

    // 可选动作：walk（异常时整段回退为 idle）
    if(!loadBuiltInGifClip(QStringLiteral(":/pet/walk.gif"),
                           QStringLiteral("walk"),
                           &totalFrames,
                           &totalBytes,
                           &pack.walk,
                           &err)){
        pack.walk = pack.idle;
        pack.warnings.append(QStringLiteral("内置 walk 动作加载失败，已回退为 idle：%1").arg(err));
    }

    // 可选动作：sleep（异常时整段回退为 idle）
    if(!loadBuiltInGifClip(QStringLiteral(":/pet/sleep.gif"),
                           QStringLiteral("sleep"),
                           &totalFrames,
                           &totalBytes,
                           &pack.sleep,
                           &err)){
        pack.sleep = pack.idle;
        pack.warnings.append(QStringLiteral("内置 sleep 动作加载失败，已回退为 idle：%1").arg(err));
    }

    pack.decodedBytes = totalBytes;
    result.ok = true;
    result.pack = pack;
    return result;
}

CharacterLoadResult CharacterPackLoader::loadFromDirectory(const QString& packDir){
    CharacterLoadResult result;

    QString rootCanonical;
    QJsonObject rootObj;
    QString manifestErr;
    if(!loadManifestJson(packDir, &rootCanonical, &rootObj, &manifestErr)){
        result.error = manifestErr;
        return result;
    }

    QString id;
    QString name;
    QString headerErr;
    if(!parseManifestHeader(rootObj, rootCanonical, &id, &name, &headerErr)){
        result.error = headerErr;
        return result;
    }

    // 校验 canvas 逻辑画布尺寸
    if(!rootObj.value(QStringLiteral("canvas")).isObject()){
        result.error = QStringLiteral("%1：缺少对象类型的 canvas 字段").arg(rootCanonical);
        return result;
    }
    const QJsonObject canvasObj = rootObj.value(QStringLiteral("canvas")).toObject();
    int canvasW = 0;
    int canvasH = 0;
    if(!readStrictInt(canvasObj, QStringLiteral("width"), &canvasW)
        || !readStrictInt(canvasObj, QStringLiteral("height"), &canvasH)
        || canvasW <= 0 || canvasH <= 0
        || canvasW > kMaxFrameDimension || canvasH > kMaxFrameDimension){
        result.error = QStringLiteral("%1：canvas.width 与 canvas.height 须为 1~%2 的正整数")
                           .arg(rootCanonical)
                           .arg(kMaxFrameDimension);
        return result;
    }

    // 校验 anchor 脚底锚点（必须落在画布边界内）
    if(!rootObj.value(QStringLiteral("anchor")).isObject()){
        result.error = QStringLiteral("%1：缺少对象类型的 anchor 字段").arg(rootCanonical);
        return result;
    }
    const QJsonObject anchorObj = rootObj.value(QStringLiteral("anchor")).toObject();
    int anchorX = 0;
    int anchorY = 0;
    if(!readStrictInt(anchorObj, QStringLiteral("x"), &anchorX)
        || !readStrictInt(anchorObj, QStringLiteral("y"), &anchorY)
        || anchorX < 0 || anchorX > canvasW
        || anchorY < 0 || anchorY > canvasH){
        result.error = QStringLiteral("%1：anchor 坐标 (%2, %3) 超出画布范围 [0..%4, 0..%5]")
                           .arg(rootCanonical)
                           .arg(anchorX)
                           .arg(anchorY)
                           .arg(canvasW)
                           .arg(canvasH);
        return result;
    }

    // 校验可选 defaultFacing（默认 "right"）
    bool defaultFacingLeft = false;
    if(rootObj.contains(QStringLiteral("defaultFacing"))){
        const QJsonValue facingVal = rootObj.value(QStringLiteral("defaultFacing"));
        if(!facingVal.isString()){
            result.error = QStringLiteral("%1：defaultFacing 必须为字符串 \"left\" 或 \"right\"").arg(rootCanonical);
            return result;
        }
        const QString facing = facingVal.toString();
        if(facing == QLatin1String("left")){
            defaultFacingLeft = true;
        }
        else if(facing == QLatin1String("right")){
            defaultFacingLeft = false;
        }
        else{
            result.error = QStringLiteral("%1：不支持的 defaultFacing 值 \"%2\"（仅支持 left/right）")
                               .arg(rootCanonical, facing);
            return result;
        }
    }

    // 校验可选 allowMirror（默认 true）
    bool allowMirror = true;
    if(rootObj.contains(QStringLiteral("allowMirror"))){
        const QJsonValue mirrorVal = rootObj.value(QStringLiteral("allowMirror"));
        if(!mirrorVal.isBool()){
            result.error = QStringLiteral("%1：allowMirror 必须为布尔值").arg(rootCanonical);
            return result;
        }
        allowMirror = mirrorVal.toBool();
    }

    // 校验 clips 动作表
    if(!rootObj.value(QStringLiteral("clips")).isObject()){
        result.error = QStringLiteral("%1：缺少对象类型的 clips 字段").arg(rootCanonical);
        return result;
    }
    const QJsonObject clipsObj = rootObj.value(QStringLiteral("clips")).toObject();

    CharacterPack pack;
    pack.id = id;
    pack.name = name;
    pack.canvasSize = QSize(canvasW, canvasH);
    pack.footAnchor = QPoint(anchorX, anchorY);
    pack.defaultFacingLeft = defaultFacingLeft;
    pack.allowMirror = allowMirror;
    pack.isBuiltIn = false;
    pack.sourceDir = rootCanonical;

    int totalFrames = 0;
    qint64 totalBytes = 0;

    // 1. 必需动作 idle：任一错误均拒绝整包
    const ExternalClipLoadResult idleRes = loadExternalClip(
        rootCanonical, clipsObj, QStringLiteral("idle"), true, totalFrames, totalBytes);
    if(idleRes.outcome != ExternalClipLoadResult::Outcome::Ok){
        result.error = QStringLiteral("%1：%2").arg(rootCanonical, idleRes.message);
        return result;
    }
    pack.idle = idleRes.clip;
    totalFrames += idleRes.framesLoaded;
    totalBytes += idleRes.bytesLoaded;

    // 2. 可选动作 walk：安全/预算超限拒绝整包，缺失或坏帧整段回退为 idle 并记警告
    const ExternalClipLoadResult walkRes = loadExternalClip(
        rootCanonical, clipsObj, QStringLiteral("walk"), false, totalFrames, totalBytes);
    if(walkRes.outcome == ExternalClipLoadResult::Outcome::RejectPack){
        result.error = QStringLiteral("%1：%2").arg(rootCanonical, walkRes.message);
        return result;
    }
    if(walkRes.outcome == ExternalClipLoadResult::Outcome::Ok){
        pack.walk = walkRes.clip;
        totalFrames += walkRes.framesLoaded;
        totalBytes += walkRes.bytesLoaded;
    }
    else{
        pack.walk = pack.idle;
        pack.warnings.append(QStringLiteral("walk 已回退为 idle：%1").arg(walkRes.message));
    }

    // 3. 可选动作 sleep：安全/预算超限拒绝整包，缺失或坏帧整段回退为 idle 并记警告
    const ExternalClipLoadResult sleepRes = loadExternalClip(
        rootCanonical, clipsObj, QStringLiteral("sleep"), false, totalFrames, totalBytes);
    if(sleepRes.outcome == ExternalClipLoadResult::Outcome::RejectPack){
        result.error = QStringLiteral("%1：%2").arg(rootCanonical, sleepRes.message);
        return result;
    }
    if(sleepRes.outcome == ExternalClipLoadResult::Outcome::Ok){
        pack.sleep = sleepRes.clip;
        totalFrames += sleepRes.framesLoaded;
        totalBytes += sleepRes.bytesLoaded;
    }
    else{
        pack.sleep = pack.idle;
        pack.warnings.append(QStringLiteral("sleep 已回退为 idle：%1").arg(sleepRes.message));
    }

    pack.decodedBytes = totalBytes;
    result.ok = true;
    result.pack = pack;
    return result;
}
