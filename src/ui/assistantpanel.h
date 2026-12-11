#pragma once
#include <QString>
#include <QWidget>
#include "assistant/focustimer.h"

class QLabel;
class QPushButton;
class QSpinBox;

class AssistantPanel : public QWidget{
    Q_OBJECT

public:
    explicit AssistantPanel(QWidget *parent = nullptr);

    void updatePhase(FocusPhase phase); //刷新阶段显示
    void updateRemaining(int remainingSeconds); //刷新倒计时
    void showReminder(const QString& message); //显示提醒

signals:
    void startFocusRequested(int durationSeconds); //请求开始专注
    void startBreakRequested(int durationSeconds); //请求开始休息
    void cancelRequested(); //请求取消

private:
    QLabel* phaseLabel_ = nullptr; //阶段标签
    QLabel* countdownLabel_ = nullptr; //倒计时标签
    QLabel* reminderLabel_ = nullptr; //提醒文案标签

    QSpinBox* focusSecondsSpin_ = nullptr; //专注秒数输入框
    QSpinBox* breakSecondsSpin_ = nullptr; //休息秒数输入框

    QPushButton* startFocusButton_ = nullptr; //开始专注按钮
    QPushButton* startBreakButton_ = nullptr; //开始休息按钮
    QPushButton* cancelButton_ = nullptr; //取消按钮

    void setupUi(); //搭建界面布局
    static QString formatDuration(int totalSeconds); //秒数格式化为 MM:SS
};


