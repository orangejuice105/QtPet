#ifndef PREFERENCES_H
#define PREFERENCES_H
#include <QPoint>
#include <QString>

//一次读写的纯值偏好快照
struct PetPreferences{
    bool alwaysOnTop = true;
    bool walkEnabled = true;
    bool hasLastPos = false; //是否存在上次保存的位置
    QPoint lastPos; //上次保存的窗口左上角坐标
    QString lastScreenName; //上次所在屏幕名
    QString selectedCharacterId = QStringLiteral("xiaohei"); //当前选中的角色包 ID
};

class Preferences{
private:
    QString filePath_; //当前使用的 .ini 文件完整路径

public:
    explicit Preferences(const QString& filePath = {});

    PetPreferences load() const; //读取偏好
    bool save(const PetPreferences& prefs) const; //保存落盘
    QString filePath() const; //查询路径
};

#endif // PREFERENCES_H
