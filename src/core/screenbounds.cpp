#include "screenbounds.h"
#include <algorithm>

namespace ScreenBounds {
    QSize fitSizeToWorkArea(const QSize& windowSize, const QRect& workArea){
        //遇到无效矩形和无效尺寸直接原样返回
        if(!workArea.isValid() || !windowSize.isValid()){
            return windowSize;
        }

        //如果原来的尺寸足够则不修改
        if(windowSize.width() <= workArea.width() && windowSize.height() <= workArea.height()){
            return windowSize;
        }

        //原尺寸不够则缩小
        return windowSize.scaled(workArea.size(),Qt::KeepAspectRatio);
    }

    QPoint clampTopLeft(const QPoint& topLeft, const QSize& windowSize, const QRect& workArea){
        if(!workArea.isValid() || !windowSize.isValid()){
            return topLeft;
        }

        QSize effectiveSize = fitSizeToWorkArea(windowSize,workArea);

        //计算上下界
        int minX = workArea.left(),maxX = workArea.left() + workArea.width() - effectiveSize.width();
        int minY = workArea.top(),maxY = workArea.top() + workArea.height() - effectiveSize.height();

        //夹紧并返回
        return QPoint(std::clamp(topLeft.x(),minX,maxX),std::clamp(topLeft.y(),minY,maxY));
    }

    QRect primaryWorkArea(const QList<ScreenInfo>& screens){
        QRect fallbackWorkArea;
        for(const ScreenInfo& screen : screens){
            //找到主屏且有效直接返回
            if(screen.isPrimary && screen.availableGeometry.isValid()){
                return screen.availableGeometry;
            }
            //没找到主屏就选第一个有效屏
            if(!fallbackWorkArea.isValid() && screen.availableGeometry.isValid()){
                fallbackWorkArea = screen.availableGeometry;
            }
        }
        return fallbackWorkArea;
    }

    QPoint centerInWorkArea(const QSize& windowSize, const QRect& workArea){
        if(!workArea.isValid() || !windowSize.isValid()){
            return {};
        }

        QSize effectiveSize = fitSizeToWorkArea(windowSize,workArea);

        int centerX = workArea.left() + (workArea.width() - effectiveSize.width()) / 2;
        int centerY = workArea.top() + (workArea.height() - effectiveSize.height()) / 2;

        return {centerX,centerY};
    }

    QPoint restoreTopLeft(const QPoint& savedTopLeft,const QSize& windowSize,const QList<ScreenInfo>& screens,const QString& preferredScreenName){
        //如果没有有效屏幕直接返回上次保存的左上角坐标
        QRect primary = primaryWorkArea(screens);
        if(!primary.isValid() || !windowSize.isValid()){
            return savedTopLeft;
        }

        QRect windowRect(savedTopLeft,windowSize); //现在占据的矩形区域
        qint64 bestArea = 0; //当前找到的最大相交面积
        int bestPriority = -1; //面积打平时的优先级操作
        QRect bestWorkArea; //胜出屏的可用工作区

        //遍历屏幕用交集面积和权重比选最佳屏
        for(const ScreenInfo& screen : screens){
            //跳过无效屏
            if(!screen.availableGeometry.isValid())continue;

            //求交集矩形
            QRect overlap = windowRect.intersected(screen.availableGeometry);
            if(overlap.isEmpty()){ //没挨着直接跳过
                continue;
            }

            //算相交面积
            qint64 area = static_cast<qint64>(overlap.width()) * static_cast<qint64>(overlap.height());
            int priority = 0; //当前屏的权重分
            //如果是偏好屏加2分
            if(!preferredScreenName.isEmpty() && screen.name == preferredScreenName){
                priority += 2;
            }
            //如果是主屏加1分
            if(screen.isPrimary){
                priority += 1;
            }

            //判断该屏的权重分是否更大
            if(area > bestArea || (area == bestArea && priority > bestPriority)){
                bestArea = area;
                bestPriority = priority;
                bestWorkArea = screen.availableGeometry;
            }
        }
        //找到屏幕
        if(bestArea > 0){
            return clampTopLeft(savedTopLeft,windowSize,bestWorkArea);
        }
        //没找到返回主屏中心
        return centerInWorkArea(windowSize,primary);
    }

    QPoint clampAfterDrag(const QPoint& topLeft,const QSize& windowSize,const QPoint& cursorGlobalPos,const QList<ScreenInfo>& screens){
        for(const ScreenInfo& screen : screens){
            //如果屏幕有效并且光标在当前屏幕
            if(screen.availableGeometry.isValid() && screen.availableGeometry.contains(cursorGlobalPos)){
                return clampTopLeft(topLeft,windowSize,screen.availableGeometry);
            }
        }
        //如果一个工作区都没找到
        return restoreTopLeft(topLeft,windowSize,screens);
    }
}
