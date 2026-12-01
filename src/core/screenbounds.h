#ifndef SCREENBOUNDS_H
#define SCREENBOUNDS_H
#include <QList>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

//屏幕工作区快照
struct ScreenInfo{
    QString name; //屏幕名
    QRect availableGeometry; //扣除任务栏后的可用工作区
    bool isPrimary = false; //是否是主屏
};

namespace ScreenBounds{
//自适应尺寸大小
QSize fitSizeToWorkArea(const QSize& windowSize,const QRect& workArea); //接收窗口尺寸和工作区

//将窗口左上角夹紧在单块工作区内
QPoint clampTopLeft(const QPoint& topLeft,const QSize& windowSize,const QRect& workArea); //topLeft: 窗口左上角坐标

//查找主屏可用工作区（带有效屏兜底）
QRect primaryWorkArea(const QList<ScreenInfo>& screens);

//计算窗口在工作区居中时的左上角坐标
QPoint centerInWorkArea(const QSize& windowSize,const QRect& workArea);

//多屏位置恢复与断屏找回
QPoint restoreTopLeft(const QPoint& savedTopLeft,const QSize& windowSize,const QList<ScreenInfo>& screens,const QString& preferredScreenName = {});

//拖动松手后的多屏收回(以拖动结束后的鼠标位置为准)
QPoint clampAfterDrag(const QPoint& topLeft,const QSize& windowSize,const QPoint& cursorGlobalPos,const QList<ScreenInfo>& screens);
}

#endif // SCREENBOUNDS_H
