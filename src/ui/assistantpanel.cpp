#include "assistantpanel.h"
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

AssistantPanel::AssistantPanel(QWidget *parent) : QWidget(parent)
{
    setupUi(); //构建控件和布局
    updatePhase(FocusPhase::Idle); //初始化按钮和阶段文案
    updateRemaining(focusSecondsSpin_->value()); //让面板刚打开时倒计时大字直接显示25:00
}

void AssistantPanel::setupUi(){
    //窗口基础设置
    setWindowTitle(QStringLiteral("QtPet 番茄助手"));
    setMinimumWidth(280);

    //创建主垂直布局
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(10); //设置相邻子控件之间的缝隙为10px
    mainLayout->setContentsMargins(16,16,16,16); //布局边缘到内部控件之间的四周留白16px

    //第一层(信息区)
    phaseLabel_ = new QLabel(this);
    countdownLabel_ = new QLabel(this);
    reminderLabel_ = new QLabel(this);
    //设置字体居中
    phaseLabel_->setAlignment(Qt::AlignCenter);
    countdownLabel_->setAlignment(Qt::AlignCenter);
    reminderLabel_->setAlignment(Qt::AlignCenter);
    QFont countdownFont = countdownLabel_->font();
    countdownFont.setPointSize(28); //设置字体大小
    countdownFont.setBold(true); //设置为加粗
    countdownLabel_->setFont(countdownFont);

    reminderLabel_->setWordWrap(true); //开启自动换行
    mainLayout->addWidget(phaseLabel_);
    mainLayout->addWidget(countdownLabel_);
    mainLayout->addWidget(reminderLabel_);

    //第二层(时间设置行)
    //水平子布局
    QHBoxLayout* durationLayout = new QHBoxLayout();
    //两个固定文字标签
    focusSecondsSpin_ = new QSpinBox(this);
    focusSecondsSpin_->setRange(1,7200); //允许输入范围
    focusSecondsSpin_->setValue(FocusTimer::kDefaultFocusSeconds); //默认值设为1500s
    focusSecondsSpin_->setSuffix(QStringLiteral(" 秒"));

    breakSecondsSpin_ = new QSpinBox(this);
    breakSecondsSpin_->setRange(1,3600);
    breakSecondsSpin_->setValue(FocusTimer::kDefaultBreakSeconds);
    breakSecondsSpin_->setSuffix(QStringLiteral(" 秒"));

    //实时预览（改秒数时上面的大倒计时跟着变）
    connect(focusSecondsSpin_,&QSpinBox::valueChanged,this,&AssistantPanel::updateRemaining);

    durationLayout->addWidget(new QLabel(QStringLiteral("专注: "),this));
    durationLayout->addWidget(focusSecondsSpin_);
    durationLayout->addWidget(new QLabel(QStringLiteral("休息: "),this));
    durationLayout->addWidget(breakSecondsSpin_);
    mainLayout->addLayout(durationLayout);

    //第三层(按钮行)
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    startFocusButton_ = new QPushButton(QStringLiteral("开始专注"),this);
    startBreakButton_ = new QPushButton(QStringLiteral("开始休息"),this);
    cancelButton_ = new QPushButton(QStringLiteral("取消"),this);

    buttonLayout->addWidget(startFocusButton_);
    buttonLayout->addWidget(startBreakButton_);
    buttonLayout->addWidget(cancelButton_);
    mainLayout->addLayout(buttonLayout);

    //把按钮点击翻译成面板的业务信号
    connect(startFocusButton_,&QPushButton::clicked,this,[this]() { emit startFocusRequested(focusSecondsSpin_->value()); });
    connect(startBreakButton_,&QPushButton::clicked,this,[this](){emit startBreakRequested(breakSecondsSpin_->value());});
    connect(cancelButton_,&QPushButton::clicked,this,[this]() { emit cancelRequested(); });
}

QString AssistantPanel::formatDuration(int totalSeconds){
    //避免出现负数
    const int safeSeconds = (totalSeconds > 0) ? totalSeconds : 0;

    //拆成分钟和余秒
    const int minutes = safeSeconds / 60;
    const int seconds = safeSeconds % 60;

    return QStringLiteral("%1:%2").arg(minutes, 2, 10, QLatin1Char('0')).arg(seconds, 2, 10, QLatin1Char('0'));
}

void AssistantPanel::updateRemaining(int remainingSeconds){
    countdownLabel_->setText(formatDuration(remainingSeconds));
}

void AssistantPanel::updatePhase(FocusPhase phase){
    switch (phase) {
    case FocusPhase::Idle:
        //改阶段文案
        phaseLabel_->setText(QStringLiteral("当前状态：空闲中"));

        //设按钮可用性
        startFocusButton_->setEnabled(true); //只有“开始专注”亮着
        startBreakButton_->setEnabled(false);
        cancelButton_->setEnabled(false);
        cancelButton_->setText(QStringLiteral("取消")); //如果刚从“等待休息”点“跳过休息”回到空闲，要把按钮字恢复成“取消”

        //设时长框可用性
        focusSecondsSpin_->setEnabled(true);
        breakSecondsSpin_->setEnabled(true);

        //恢复倒计时大字
        updateRemaining(focusSecondsSpin_->value());
        break;

    case FocusPhase::Focusing:
        phaseLabel_->setText(QStringLiteral("当前状态：专注中"));

        reminderLabel_->clear();

        startFocusButton_->setEnabled(false);
        startBreakButton_->setEnabled(false);
        cancelButton_->setEnabled(true);
        cancelButton_->setText(QStringLiteral("取消"));

        //锁死时长框：计时中途不能乱改时长
        focusSecondsSpin_->setEnabled(false);
        breakSecondsSpin_->setEnabled(false);
        break;

    case FocusPhase::WaitingForBreak:
        phaseLabel_->setText(QStringLiteral("专注完成，等待开始休息"));

        startFocusButton_->setEnabled(false);
        startBreakButton_->setEnabled(true); //亮起“开始休息”
        cancelButton_->setEnabled(true);
        cancelButton_->setText(QStringLiteral("跳过休息"));

        focusSecondsSpin_->setEnabled(false);
        breakSecondsSpin_->setEnabled(true);
        break;

    case FocusPhase::Breaking:
        phaseLabel_->setText(QStringLiteral("当前状态：休息中"));
        reminderLabel_->clear(); //清空旧提醒

        startFocusButton_->setEnabled(false);
        startBreakButton_->setEnabled(false);
        cancelButton_->setEnabled(true); //允许提前结束休息
        cancelButton_->setText(QStringLiteral("取消"));

        focusSecondsSpin_->setEnabled(false);
        breakSecondsSpin_->setEnabled(false);
        break;

    default:
        break;
    }
}

void AssistantPanel::showReminder(const QString& message){
    reminderLabel_->setText(message); //提醒文案写进提示区
    show();
    raise();
    activateWindow(); //激活窗口并让任务栏高亮提醒用户注意
}



































