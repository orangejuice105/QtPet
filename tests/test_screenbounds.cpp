#include <QtTest>
#include "core/screenbounds.h"

class TestScreenBounds : public QObject{
    Q_OBJECT
private slots:
    // 测试：负坐标副屏下，超左上界、超右下界与合法区间内三种坐标的边界夹紧
    void clampNegativeSecondaryScreen(){
        const QRect workArea(-1920,-200,1920,1040);
        const QSize windowSize(180,180);

        QCOMPARE(ScreenBounds::clampTopLeft(QPoint(-2000,-300),windowSize,workArea),QPoint(-1920,-200));
        QCOMPARE(ScreenBounds::clampTopLeft(QPoint(-50,900),windowSize,workArea),QPoint(-180,660));
        QCOMPARE(ScreenBounds::clampTopLeft(QPoint(-500,100),windowSize,workArea),QPoint(-500,100));
    }

    // 测试：窗口尺寸大于工作区时，先保持纵横比缩小再安全夹紧（防 std::clamp 上下界倒挂）
    void fitOversizedWindowAndClamp(){
        const QRect tinyWorkArea(100, 50, 100, 80);
        const QSize windowSize(180, 180);

        QCOMPARE(ScreenBounds::fitSizeToWorkArea(windowSize,tinyWorkArea),QSize(80,80));
        QCOMPARE(ScreenBounds::clampTopLeft(QPoint(500,500),windowSize,tinyWorkArea),QPoint(120,50));
    }

    // 测试：跨屏恢复时按最大交叠面积选屏；面积打平时优先偏好屏，其次主屏
    void restoreByOverlapAndTieBreak(){
        const QList<ScreenInfo> screens = {
            {QStringLiteral("LEFT"), QRect(-1000, 0, 1000, 800), false},
            {QStringLiteral("PRIMARY"), QRect(0, 0, 1000, 800), true}
        };
        const QSize windowSize(200, 200);

        // 左副屏交叠宽 140 > 右主屏 60 -> 选左副屏并夹紧到 [-1000, -200]
        QCOMPARE(ScreenBounds::restoreTopLeft(QPoint(-140, 100), windowSize, screens),
                 QPoint(-200, 100));

        // 左右各占 100 面积打平，无偏好名 -> 主屏胜出并夹紧到 [0, 800]
        QCOMPARE(ScreenBounds::restoreTopLeft(QPoint(-100, 100), windowSize, screens),
                 QPoint(0, 100));

        // 同样面积打平，但指定偏好屏为 LEFT -> 偏好屏(+2) 压过主屏(+1)
        QCOMPARE(ScreenBounds::restoreTopLeft(QPoint(-100, 100), windowSize, screens, QStringLiteral("LEFT")),
                 QPoint(-200, 100));
    }

    // 测试：原副屏断开后，保存坐标与现有屏幕零交叠时居中找回主屏
    void restoreFallbackWhenDisconnected(){
        const QList<ScreenInfo> screens = {
            {QStringLiteral("PRIMARY"), QRect(0, 0, 1000, 800), true}
        };
        const QSize windowSize(200, 200);

        // 原位置 (-1500, 200) 完全悬空 -> 回主屏居中 (400, 300)
        QCOMPARE(ScreenBounds::restoreTopLeft(QPoint(-1500, 200), windowSize, screens),
                 QPoint(400, 300));
    }

    // 测试：拖动松手优先按光标所在屏收回；光标掉进两屏逻辑空隙时依次按最大交叠屏、主屏兜底
    void clampAfterDragCursorAndGap(){
        // 两块不相邻屏幕：左屏 [-1000, 0)，中间 [0, 200) 是逻辑空隙，右主屏 [200, 1200)
        const QList<ScreenInfo> screens = {
            {QStringLiteral("LEFT"), QRect(-1000, 0, 1000, 800), false},
            {QStringLiteral("PRIMARY"), QRect(200, 0, 1000, 800), true}
        };

        // 情况 A：光标落在左屏内 -> 即使窗口身子偏右，仍尊重光标归属收进左屏
        QCOMPARE(ScreenBounds::clampAfterDrag(QPoint(150, 100), QSize(200, 200), QPoint(-10, 150), screens),
                 QPoint(-200, 100));

        // 情况 B：光标落在空隙 (100, 150)，但窗口与右屏有交叠 -> 兜底按最大交叠屏收进右屏
        QCOMPARE(ScreenBounds::clampAfterDrag(QPoint(150, 100), QSize(200, 200), QPoint(100, 150), screens),
                 QPoint(200, 100));

        // 情况 C：光标与整个窗口 [10, 190) 都彻底悬在空隙内 -> 最终兜底回主屏居中 (610, 310)
        QCOMPARE(ScreenBounds::clampAfterDrag(QPoint(10, 100), QSize(180, 180), QPoint(100, 150), screens),
                 QPoint(610, 310));
    }

    // 测试：无有效主屏标记时跳过脏矩形、兜底首个有效屏；全无效时返回无效矩形
    void primaryWorkAreaFallback(){
        const QList<ScreenInfo> screens = {
            {QStringLiteral("BROKEN_PRIMARY"), QRect(100, 100, -50, -50), true},
            {QStringLiteral("FIRST_VALID"), QRect(0, 0, 1280, 720), false},
            {QStringLiteral("SECOND_VALID"), QRect(1280, 0, 1920, 1040), false}
        };
        QCOMPARE(ScreenBounds::primaryWorkArea(screens), QRect(0, 0, 1280, 720));

        const QList<ScreenInfo> allInvalid = {
            {QStringLiteral("BAD"), QRect(10, 10, -20, -20), true}
        };
        QVERIFY(!ScreenBounds::primaryWorkArea(allInvalid).isValid());
        QVERIFY(!ScreenBounds::primaryWorkArea({}).isValid());
    }
};


QTEST_GUILESS_MAIN(TestScreenBounds)

#include "test_screenbounds.moc"