#include "preferences.h"
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

//决定配置文件 .ini 要存在硬盘的哪个路径
Preferences::Preferences(const QString& filePath){
    if(!filePath.isEmpty()){
        filePath_ = filePath;
    }
    else{
        //自动找用户配置目录
        const QString configDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        if(!configDir.isEmpty()){
            //拼接文件名
            filePath_ = QDir(configDir).filePath(QStringLiteral("settings.ini"));
        }
    }
}

QString Preferences::filePath() const{
    return filePath_;
}

PetPreferences Preferences::load() const{
    PetPreferences prefs; //默认偏好快照
    if(filePath_.isEmpty()){
        return prefs;
    }

    QSettings settings(filePath_,QSettings::IniFormat); //打开ini(账本)
    //读取常规项
    prefs.alwaysOnTop = settings.value(QStringLiteral("window/alwaysOnTop"),prefs.alwaysOnTop).toBool();
    prefs.walkEnabled = settings.value(QStringLiteral("pet/walkEnabled"),prefs.walkEnabled).toBool();
    prefs.lastScreenName = settings.value(QStringLiteral("window/lastScreenName"),prefs.lastScreenName).toString();
    const QString savedCharacterId = settings.value(
        QStringLiteral("pet/selectedCharacterId"),
        prefs.selectedCharacterId).toString().trimmed();
    if(!savedCharacterId.isEmpty()){
        prefs.selectedCharacterId = savedCharacterId;
    }

    //读取坐标并返回prefs
    const bool savedHasPos = settings.value(QStringLiteral("window/hasLastPos"), false).toBool();
    if(savedHasPos){
        bool okX = false,okY = false;
        const int x = settings.value(QStringLiteral("window/lastPosX")).toInt(&okX);
        const int y = settings.value(QStringLiteral("window/lastPosY")).toInt(&okY);
        if(okX && okY){
            prefs.hasLastPos = true;
            prefs.lastPos = QPoint(x,y);
        }
    }
    return prefs;
}

bool Preferences::save(const PetPreferences& prefs) const{
    if(filePath_.isEmpty())return false;

    //确保目录存在
    const QDir dir = QFileInfo(filePath_).dir();
    //如果目录不存在且创建失败
    if(!dir.exists() && !dir.mkpath(QStringLiteral(".")))return false;

    //记录
    QSettings settings(filePath_, QSettings::IniFormat);
    settings.setValue(QStringLiteral("window/alwaysOnTop"),prefs.alwaysOnTop);
    settings.setValue(QStringLiteral("pet/walkEnabled"),prefs.walkEnabled);
    settings.setValue(QStringLiteral("window/hasLastPos"),prefs.hasLastPos);
    settings.setValue(QStringLiteral("window/lastPosX"),prefs.lastPos.x());
    settings.setValue(QStringLiteral("window/lastPosY"),prefs.lastPos.y());
    settings.setValue(QStringLiteral("window/lastScreenName"),prefs.lastScreenName);
    settings.setValue(QStringLiteral("pet/selectedCharacterId"),prefs.selectedCharacterId);

    //刷盘并返回是否无错
    settings.sync();
    return settings.status() == QSettings::NoError;
}





















