#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include "assets/characterpackloader.h"

namespace {

bool writeTextFile(const QString& filePath, const QByteArray& content){
    const QDir parentDir = QFileInfo(filePath).dir();
    if(!parentDir.exists() && !parentDir.mkpath(QStringLiteral("."))){
        return false;
    }
    QFile f(filePath);
    if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate)){
        return false;
    }
    return f.write(content) == content.size();
}

bool writeSolidPng(const QString& filePath, int width, int height, const QColor& color = QColor(100, 180, 255, 255)){
    const QDir parentDir = QFileInfo(filePath).dir();
    if(!parentDir.exists() && !parentDir.mkpath(QStringLiteral("."))){
        return false;
    }
    QImage img(width, height, QImage::Format_ARGB32);
    img.fill(color);
    return img.save(filePath, "PNG");
}

QJsonObject makeBasicManifest(const QString& id,
                              const QString& name,
                              const QStringList& idleFrames,
                              const QStringList& walkFrames = {},
                              const QStringList& sleepFrames = {}){
    QJsonObject clips;
    auto makeClip = [](const QStringList& frames, int fps = 10, bool loop = true){
        QJsonArray arr;
        for(const QString& f : frames){
            arr.append(f);
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("fps"), fps);
        obj.insert(QStringLiteral("loop"), loop);
        obj.insert(QStringLiteral("frames"), arr);
        return obj;
    };

    clips.insert(QStringLiteral("idle"), makeClip(idleFrames));
    if(!walkFrames.isEmpty()){
        clips.insert(QStringLiteral("walk"), makeClip(walkFrames, 12, true));
    }
    if(!sleepFrames.isEmpty()){
        clips.insert(QStringLiteral("sleep"), makeClip(sleepFrames, 8, true));
    }

    QJsonObject canvas;
    canvas.insert(QStringLiteral("width"), 120);
    canvas.insert(QStringLiteral("height"), 120);

    QJsonObject anchor;
    anchor.insert(QStringLiteral("x"), 60);
    anchor.insert(QStringLiteral("y"), 110);

    QJsonObject root;
    root.insert(QStringLiteral("manifestVersion"), 1);
    root.insert(QStringLiteral("id"), id);
    root.insert(QStringLiteral("name"), name);
    root.insert(QStringLiteral("canvas"), canvas);
    root.insert(QStringLiteral("anchor"), anchor);
    root.insert(QStringLiteral("defaultFacing"), QStringLiteral("right"));
    root.insert(QStringLiteral("allowMirror"), true);
    root.insert(QStringLiteral("clips"), clips);
    return root;
}

bool writeManifest(const QString& packDir, const QJsonObject& manifestObj){
    const QByteArray data = QJsonDocument(manifestObj).toJson(QJsonDocument::Indented);
    return writeTextFile(QDir(packDir).filePath(QStringLiteral("manifest.json")), data);
}

} // namespace

class TestCharacterPack : public QObject
{
    Q_OBJECT

private slots:
    // 测试 1：内置默认角色包（罗小黑）能脱离 GUI 正常加载并产出统一结构
    void loadsBuiltInXiaoheiPack()
    {
        const CharacterLoadResult res = CharacterPackLoader::loadBuiltInPack();
        QVERIFY2(res.ok, qPrintable(res.error));
        QCOMPARE(res.pack.id, QStringLiteral("xiaohei"));
        QCOMPARE(res.pack.name, QStringLiteral("罗小黑"));
        QCOMPARE(res.pack.isBuiltIn, true);
        QCOMPARE(res.pack.canvasSize, QSize(120, 120));
        QCOMPARE(res.pack.defaultFacingLeft, true);
        QCOMPARE(res.pack.allowMirror, true);
        QVERIFY(!res.pack.idle.frames.isEmpty());
        QVERIFY(!res.pack.walk.frames.isEmpty());
        QVERIFY(!res.pack.sleep.frames.isEmpty());
        QVERIFY(res.pack.decodedBytes > 0);
        QVERIFY(res.pack.decodedBytes <= CharacterPackLoader::kMaxDecodedBytes);
        QVERIFY(res.pack.warnings.isEmpty());
    }

    // 测试 2：仓库自带的外部波奇酱角色包（pets/bocchi）能完整通过校验与解码
    void loadsRealBocchiPackFromRepository()
    {
        const QString bocchiDir = QDir(QStringLiteral(QTPET_SOURCE_DIR))
                                      .filePath(QStringLiteral("pets/bocchi"));
        const CharacterLoadResult res = CharacterPackLoader::loadFromDirectory(bocchiDir);
        QVERIFY2(res.ok, qPrintable(res.error));
        QCOMPARE(res.pack.id, QStringLiteral("bocchi"));
        QCOMPARE(res.pack.name, QStringLiteral("波奇酱"));
        QCOMPARE(res.pack.isBuiltIn, false);
        QCOMPARE(res.pack.canvasSize, QSize(136, 136));
        QCOMPARE(res.pack.footAnchor, QPoint(68, 130));
        QCOMPARE(res.pack.defaultFacingLeft, true);
        QCOMPARE(res.pack.allowMirror, true);
        QCOMPARE(res.pack.idle.frames.size(), 17);
        QCOMPARE(res.pack.walk.frames.size(), 15);
        QCOMPARE(res.pack.sleep.frames.size(), 15);
        QVERIFY(res.pack.decodedBytes > 0);
        QVERIFY(res.pack.decodedBytes <= CharacterPackLoader::kMaxDecodedBytes);
        QVERIFY(res.pack.warnings.isEmpty());
    }

    // 测试 3：坏 JSON、未知 manifestVersion 及非法元字段全部被明确拒绝
    void rejectsCorruptJsonAndUnknownVersion()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 3.1 损坏 JSON
        const QString badJsonDir = QDir(tempDir.path()).filePath(QStringLiteral("bad_json"));
        QVERIFY(writeTextFile(QDir(badJsonDir).filePath(QStringLiteral("manifest.json")), "{broken json"));
        const CharacterLoadResult badJsonRes = CharacterPackLoader::loadFromDirectory(badJsonDir);
        QVERIFY(!badJsonRes.ok);
        QVERIFY(!badJsonRes.error.isEmpty());

        // 3.2 未知主版本号 manifestVersion = 2
        const QString badVerDir = QDir(tempDir.path()).filePath(QStringLiteral("bad_ver"));
        QVERIFY(writeSolidPng(QDir(badVerDir).filePath(QStringLiteral("idle/0001.png")), 32, 32));
        QJsonObject verManifest = makeBasicManifest(QStringLiteral("ver2"), QStringLiteral("未来包"),
                                                    {QStringLiteral("idle/0001.png")});
        verManifest.insert(QStringLiteral("manifestVersion"), 2);
        QVERIFY(writeManifest(badVerDir, verManifest));
        const CharacterLoadResult badVerRes = CharacterPackLoader::loadFromDirectory(badVerDir);
        QVERIFY(!badVerRes.ok);
        QVERIFY(badVerRes.error.contains(QStringLiteral("manifestVersion")));

        // 3.3 非法 anchor 越出画布
        const QString badAnchorDir = QDir(tempDir.path()).filePath(QStringLiteral("bad_anchor"));
        QVERIFY(writeSolidPng(QDir(badAnchorDir).filePath(QStringLiteral("idle/0001.png")), 32, 32));
        QJsonObject anchorManifest = makeBasicManifest(QStringLiteral("bad_anchor"), QStringLiteral("越界锚点"),
                                                       {QStringLiteral("idle/0001.png")});
        QJsonObject badAnchor;
        badAnchor.insert(QStringLiteral("x"), 200);
        badAnchor.insert(QStringLiteral("y"), 100);
        anchorManifest.insert(QStringLiteral("anchor"), badAnchor);
        QVERIFY(writeManifest(badAnchorDir, anchorManifest));
        const CharacterLoadResult badAnchorRes = CharacterPackLoader::loadFromDirectory(badAnchorDir);
        QVERIFY(!badAnchorRes.ok);
    }

    // 测试 4：路径安全边界测试（.. 穿越、盘符、UNC、URL、非 PNG、相似前缀目录及 Windows 目录联接）
    void rejectsPathTraversalProtocolsAndJunctions()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString packDir = QDir(tempDir.path()).filePath(QStringLiteral("pack"));
        const QString siblingDir = QDir(tempDir.path()).filePath(QStringLiteral("pack2"));
        QVERIFY(writeSolidPng(QDir(packDir).filePath(QStringLiteral("idle/0001.png")), 32, 32));
        QVERIFY(writeSolidPng(QDir(siblingDir).filePath(QStringLiteral("secret.png")), 32, 32));

        // 攻击载荷放在可选动作 walk 里，依然必须整包拒绝（绝不能静默降级）
        const QStringList evilPaths = {
            QStringLiteral("../pack2/secret.png"),
            QStringLiteral("C:/Windows/secret.png"),
            QStringLiteral("file:///C:/secret.png"),
            QStringLiteral(":/pet/idle.gif"),
            QStringLiteral("\\\\server\\share\\a.png"),
            QStringLiteral("/absolute/a.png"),
            QStringLiteral("idle/not_png.jpg"),
            QStringLiteral("idle/0001.png:stream")
        };

        for(const QString& evil : evilPaths){
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("evil_test"),
                QStringLiteral("恶意包"),
                {QStringLiteral("idle/0001.png")},
                {evil});
            QVERIFY(writeManifest(packDir, manifest));

            const CharacterLoadResult res = CharacterPackLoader::loadFromDirectory(packDir);
            QVERIFY2(!res.ok, qPrintable(QStringLiteral("路径本应被拒绝却放行了：%1").arg(evil)));
        }

#ifdef Q_OS_WIN
        // Windows NTFS 目录联接（junction）无需管理员权限即可创建，验证能真实拦截联接绕过
        const QString junctionPath = QDir::toNativeSeparators(QDir(packDir).filePath(QStringLiteral("walk")));
        const QString targetPath = QDir::toNativeSeparators(siblingDir);
        const int exitCode = QProcess::execute(
            QStringLiteral("cmd"),
            {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"), junctionPath, targetPath});
        if(exitCode == 0){
            const QJsonObject junctionManifest = makeBasicManifest(
                QStringLiteral("junction_test"),
                QStringLiteral("联接逃逸包"),
                {QStringLiteral("idle/0001.png")},
                {QStringLiteral("walk/secret.png")});
            QVERIFY(writeManifest(packDir, junctionManifest));

            const CharacterLoadResult junctionRes = CharacterPackLoader::loadFromDirectory(packDir);
            // 无论断言成功与否，先删除联接以免干扰临时目录清理
            QProcess::execute(QStringLiteral("cmd"), {QStringLiteral("/c"), QStringLiteral("rmdir"), junctionPath});

            QVERIFY2(!junctionRes.ok, "Windows 目录联接（junction）越界访问必须被整包拒绝");
        }
#endif
    }

    // 测试 5：解码预算超限拦截（单边 > 1024px、总帧数 > 128、累计 RGBA 内存 > 64 MiB）
    void rejectsDecodeBudgetOverruns()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 5.1 单帧宽/高超过 1024px（即使在可选 walk 中也必须整包拒绝）
        {
            const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("over_dim"));
            QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/0001.png")), 32, 32));
            QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("walk/wide.png")), 1025, 4));
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("over_dim"), QStringLiteral("超宽图"),
                {QStringLiteral("idle/0001.png")},
                {QStringLiteral("walk/wide.png")});
            QVERIFY(writeManifest(dir, manifest));

            const CharacterLoadResult res = CharacterPackLoader::loadFromDirectory(dir);
            QVERIFY(!res.ok);
            QVERIFY(res.error.contains(QStringLiteral("1024")));
        }

        // 5.2 总帧数超过 128 帧（129 帧）
        {
            const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("over_frames"));
            QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/0001.png")), 16, 16));
            QStringList idleFrames;
            for(int i = 0; i < 129; ++i){
                idleFrames.append(QStringLiteral("idle/0001.png"));
            }
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("over_frames"), QStringLiteral("超帧数"), idleFrames);
            QVERIFY(writeManifest(dir, manifest));

            const CharacterLoadResult res = CharacterPackLoader::loadFromDirectory(dir);
            QVERIFY(!res.ok);
            QVERIFY(res.error.contains(QStringLiteral("128")));
        }

        // 5.3 累计解码内存超过 64 MiB（17 帧 1024x1024 = 68 MiB > 64 MiB）
        {
            const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("over_bytes"));
            QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/big.png")), 1024, 1024));
            QStringList idleFrames;
            for(int i = 0; i < 17; ++i){
                idleFrames.append(QStringLiteral("idle/big.png"));
            }
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("over_bytes"), QStringLiteral("超内存"), idleFrames);
            QVERIFY(writeManifest(dir, manifest));

            const CharacterLoadResult res = CharacterPackLoader::loadFromDirectory(dir);
            QVERIFY(!res.ok);
            QVERIFY(res.error.contains(QStringLiteral("64 MiB")));
        }
    }

    // 测试 6：必需动作 idle 缺失或损坏时整包拒绝
    void rejectsMissingOrCorruptIdleClip()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 6.1 idle 帧文件缺失
        {
            const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("missing_idle"));
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("missing_idle"), QStringLiteral("缺待机"),
                {QStringLiteral("idle/missing.png")});
            QVERIFY(writeManifest(dir, manifest));
            QVERIFY(!CharacterPackLoader::loadFromDirectory(dir).ok);
        }

        // 6.2 idle 帧为损坏字节
        {
            const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("corrupt_idle"));
            QVERIFY(writeTextFile(QDir(dir).filePath(QStringLiteral("idle/0001.png")), "not a valid png"));
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("corrupt_idle"), QStringLiteral("坏待机"),
                {QStringLiteral("idle/0001.png")});
            QVERIFY(writeManifest(dir, manifest));
            QVERIFY(!CharacterPackLoader::loadFromDirectory(dir).ok);
        }

        // 6.3 idle 同一片段内帧尺寸不一致
        {
            const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("mismatch_idle"));
            QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/0001.png")), 32, 32));
            QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/0002.png")), 64, 64));
            const QJsonObject manifest = makeBasicManifest(
                QStringLiteral("mismatch_idle"), QStringLiteral("尺寸不一致"),
                {QStringLiteral("idle/0001.png"), QStringLiteral("idle/0002.png")});
            QVERIFY(writeManifest(dir, manifest));
            QVERIFY(!CharacterPackLoader::loadFromDirectory(dir).ok);
        }
    }

    // 测试 7：可选动作 walk/sleep 缺失或包含坏帧时，整段回退为 idle 并产生精确诊断警告
    void optionalWalkAndSleepFallbackToIdleWithWarnings()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString dir = QDir(tempDir.path()).filePath(QStringLiteral("degraded_pack"));
        QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/0001.png")), 40, 40));
        QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("idle/0002.png")), 40, 40));
        QVERIFY(writeSolidPng(QDir(dir).filePath(QStringLiteral("walk/0001.png")), 40, 40));
        QVERIFY(writeTextFile(QDir(dir).filePath(QStringLiteral("walk/0002.png")), "corrupted bytes"));

        // walk 有坏帧 walk/0002.png，sleep 指向缺失文件 sleep/missing.png
        const QJsonObject manifest = makeBasicManifest(
            QStringLiteral("degraded"),
            QStringLiteral("降级测试角色"),
            {QStringLiteral("idle/0001.png"), QStringLiteral("idle/0002.png")},
            {QStringLiteral("walk/0001.png"), QStringLiteral("walk/0002.png")},
            {QStringLiteral("sleep/missing.png")});
        QVERIFY(writeManifest(dir, manifest));

        const CharacterLoadResult res = CharacterPackLoader::loadFromDirectory(dir);
        QVERIFY2(res.ok, qPrintable(res.error));
        QCOMPARE(res.pack.idle.frames.size(), 2);
        // walk 与 sleep 整段回退为 idle（2 帧）
        QCOMPARE(res.pack.walk.frames.size(), 2);
        QCOMPARE(res.pack.sleep.frames.size(), 2);
        QCOMPARE(res.pack.warnings.size(), 2);
        const QString joinedWarnings = res.pack.warnings.join(QLatin1Char('\n'));
        QVERIFY(joinedWarnings.contains(QStringLiteral("walk/0002.png")));
        QVERIFY(joinedWarnings.contains(QStringLiteral("sleep/missing.png")));
    }

    // 测试 8：scanPacks 正确检测同 ID 冲突（含与内置包冲突）、损坏包错误与重复根目录去重
    void scanPacksDetectsDuplicateIdsAndDeduplicatesRoots()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString petsRoot = QDir(tempDir.path()).filePath(QStringLiteral("pets"));

        // 角色 A（合法，按目录名排在 B 前面）
        const QString dirA = QDir(petsRoot).filePath(QStringLiteral("a_first"));
        QVERIFY(writeManifest(dirA, makeBasicManifest(QStringLiteral("dup_id"), QStringLiteral("角色A"),
                                                      {QStringLiteral("idle/0001.png")})));
        // 角色 B（与 A 冲突同 ID）
        const QString dirB = QDir(petsRoot).filePath(QStringLiteral("b_second"));
        QVERIFY(writeManifest(dirB, makeBasicManifest(QStringLiteral("DUP_ID"), QStringLiteral("角色B"),
                                                      {QStringLiteral("idle/0001.png")})));
        // 尝试劫持内置 xiaohei ID
        const QString dirHijack = QDir(petsRoot).filePath(QStringLiteral("c_hijack"));
        QVERIFY(writeManifest(dirHijack, makeBasicManifest(QStringLiteral("xiaohei"), QStringLiteral("假小黑"),
                                                           {QStringLiteral("idle/0001.png")})));
        // 坏 manifest
        const QString dirBroken = QDir(petsRoot).filePath(QStringLiteral("d_broken"));
        QVERIFY(writeTextFile(QDir(dirBroken).filePath(QStringLiteral("manifest.json")), "{bad"));

        // 刻意传两次同一根目录，验证扫描器自动去重不会产生误报
        const CharacterScanResult scan = CharacterPackLoader::scanPacks({petsRoot, petsRoot});

        // 最终仅应有内置 xiaohei + 首个合法 dup_id（共 2 个）
        QCOMPARE(scan.entries.size(), 2);
        QCOMPARE(scan.entries.at(0).id, QStringLiteral("xiaohei"));
        QCOMPARE(scan.entries.at(0).isBuiltIn, true);
        QCOMPARE(scan.entries.at(1).id, QStringLiteral("dup_id"));
        QCOMPARE(scan.entries.at(1).name, QStringLiteral("角色A"));

        // 3 条可定位错误：dup_id 冲突、xiaohei 冲突、d_broken 坏 JSON
        QCOMPARE(scan.errors.size(), 3);
    }
};

QTEST_GUILESS_MAIN(TestCharacterPack)

#include "test_characterpack.moc"
