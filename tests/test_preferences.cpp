#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
#include "settings/preferences.h"

class TestPreferences : public QObject
{
    Q_OBJECT

private slots:
    // 测试：首次启动配置文件尚不存在时，load() 返回干净的默认偏好
    void defaultsWhenFileDoesNotExist()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("missing.ini"));
        Preferences store(iniPath);
        QCOMPARE(store.filePath(), iniPath);

        const PetPreferences loaded = store.load();
        QCOMPARE(loaded.alwaysOnTop, true);
        QCOMPARE(loaded.walkEnabled, true);
        QCOMPARE(loaded.hasLastPos, false);
        QCOMPARE(loaded.lastPos, QPoint(0, 0));
        QCOMPARE(loaded.lastScreenName, QString());
        QCOMPARE(loaded.selectedCharacterId, QStringLiteral("xiaohei"));
    }

    // 测试：父目录不存在时 save() 自动递归建目录，并完整保存/读回负坐标副屏等全部字段
    void saveAndLoadRoundTripCreatesMissingDir()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("nested/sub/settings.ini"));
        Preferences writer(iniPath);

        PetPreferences toSave;
        toSave.alwaysOnTop = false;
        toSave.walkEnabled = false;
        toSave.hasLastPos = true;
        toSave.lastPos = QPoint(-1450, 220);
        toSave.lastScreenName = QStringLiteral("\\\\.\\DISPLAY2");
        toSave.selectedCharacterId = QStringLiteral("bocchi");

        QVERIFY(writer.save(toSave));

        // 新建独立实例重新从磁盘读取，模拟关闭程序后重启
        Preferences reader(iniPath);
        const PetPreferences loaded = reader.load();
        QCOMPARE(loaded.alwaysOnTop, false);
        QCOMPARE(loaded.walkEnabled, false);
        QCOMPARE(loaded.hasLastPos, true);
        QCOMPARE(loaded.lastPos, QPoint(-1450, 220));
        QCOMPARE(loaded.lastScreenName, QStringLiteral("\\\\.\\DISPLAY2"));
        QCOMPARE(loaded.selectedCharacterId, QStringLiteral("bocchi"));
    }

    // 测试：显式保存在原点 (0, 0) 时，hasLastPos 必须保持 true（区分“首次未保存”）
    void zeroOriginPositionIsPreserved()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("origin.ini"));
        Preferences store(iniPath);

        PetPreferences toSave;
        toSave.hasLastPos = true;
        toSave.lastPos = QPoint(0, 0);
        QVERIFY(store.save(toSave));

        const PetPreferences loaded = store.load();
        QCOMPARE(loaded.hasLastPos, true);
        QCOMPARE(loaded.lastPos, QPoint(0, 0));
    }

    // 测试：INI 坐标字段被破坏成非法文本时，安全降级为 hasLastPos=false 而不影响其他偏好
    void corruptedCoordinatesFallbackSafely()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("corrupt.ini"));
        {
            QSettings raw(iniPath, QSettings::IniFormat);
            raw.setValue(QStringLiteral("window/alwaysOnTop"), false);
            raw.setValue(QStringLiteral("pet/walkEnabled"), false);
            raw.setValue(QStringLiteral("window/hasLastPos"), true);
            raw.setValue(QStringLiteral("window/lastPosX"), QStringLiteral("not_a_number"));
            raw.setValue(QStringLiteral("window/lastPosY"), 300);
            raw.sync();
        }

        Preferences store(iniPath);
        const PetPreferences loaded = store.load();
        QCOMPARE(loaded.alwaysOnTop, false);
        QCOMPARE(loaded.walkEnabled, false);
        QCOMPARE(loaded.hasLastPos, false);
    }

    // 测试：INI 中的角色 ID 为空白字符串时，自动回退为内置默认角色 "xiaohei"
    void blankCharacterIdFallsBackToDefault()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("blank_char.ini"));
        {
            QSettings raw(iniPath, QSettings::IniFormat);
            raw.setValue(QStringLiteral("pet/selectedCharacterId"), QStringLiteral("   "));
            raw.sync();
        }

        Preferences store(iniPath);
        const PetPreferences loaded = store.load();
        QCOMPARE(loaded.selectedCharacterId, QStringLiteral("xiaohei"));
    }
};

QTEST_GUILESS_MAIN(TestPreferences)

#include "test_preferences.moc"
