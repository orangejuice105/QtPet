#include "assistantpanel.h"
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFrame>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QListView>
#include <QStringList>
#include "ui/tasklistmodel.h"

AssistantPanel::AssistantPanel(QWidget *parent) : QWidget(parent)
{
    setupUi(); //构建控件和布局
    updatePhase(FocusPhase::Idle); //初始化按钮和阶段文案
    updateRemaining(focusSecondsSpin_->value()); //让面板刚打开时倒计时大字直接显示25:00
    syncTaskEditorFromSelection(); //初始自动灰掉依赖选中行的按钮
}

void AssistantPanel::setupUi(){
    //窗口基础设置
    setWindowTitle(QStringLiteral("助手面板"));
    setMinimumWidth(420);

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

    //细横分隔线（把番茄钟和待办漂亮隔开）
    QFrame* divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Sunken);
    mainLayout->addWidget(divider);

    //区域小标题
    mainLayout->addWidget(new QLabel(QStringLiteral("待办与提醒"), this));

    //待确认提醒摘要标签
    pendingDueLabel_ = new QLabel(this);
    pendingDueLabel_->setWordWrap(true);
    pendingDueLabel_->setStyleSheet(QStringLiteral("color: #c05621;"));
    mainLayout->addWidget(pendingDueLabel_);

    //待办列表展示框
    taskListView_ = new QListView(this);
    taskListView_->setSelectionMode(QAbstractItemView::SingleSelection);
    taskListView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    taskListView_->setMinimumHeight(140);
    mainLayout->addWidget(taskListView_);

    //标题输入行
    QHBoxLayout* titleLayout = new QHBoxLayout();
    taskTitleEdit_ = new QLineEdit(this);
    taskTitleEdit_->setPlaceholderText(QStringLiteral("输入待办标题（1~200字）"));
    titleLayout->addWidget(new QLabel(QStringLiteral("标题:"), this));
    titleLayout->addWidget(taskTitleEdit_);
    mainLayout->addLayout(titleLayout);

    //提醒开关与本地时间选择行
    QHBoxLayout* dueLayout = new QHBoxLayout();
    dueEnabledCheck_ = new QCheckBox(QStringLiteral("启用提醒"), this);
    dueDateTimeEdit_ = new QDateTimeEdit(QDateTime::currentDateTime().addSecs(60), this);
    dueDateTimeEdit_->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    dueDateTimeEdit_->setCalendarPopup(true);
    dueDateTimeEdit_->setEnabled(false);
    connect(dueEnabledCheck_, &QCheckBox::toggled, dueDateTimeEdit_, &QDateTimeEdit::setEnabled);
    dueLayout->addWidget(dueEnabledCheck_);
    dueLayout->addWidget(dueDateTimeEdit_);
    mainLayout->addLayout(dueLayout);

    //5 个操作按钮行 + 错误红字标签 + 5 条按钮信号
    QHBoxLayout* taskButtonLayout = new QHBoxLayout();
    addTaskButton_ = new QPushButton(QStringLiteral("新建"), this);
    saveTaskButton_ = new QPushButton(QStringLiteral("保存修改"), this);
    toggleDoneButton_ = new QPushButton(QStringLiteral("标记完成"), this);
    ackTaskButton_ = new QPushButton(QStringLiteral("确认提醒"), this);
    deleteTaskButton_ = new QPushButton(QStringLiteral("删除"), this);

    taskButtonLayout->addWidget(addTaskButton_);
    taskButtonLayout->addWidget(saveTaskButton_);
    taskButtonLayout->addWidget(toggleDoneButton_);
    taskButtonLayout->addWidget(ackTaskButton_);
    taskButtonLayout->addWidget(deleteTaskButton_);
    mainLayout->addLayout(taskButtonLayout);

    taskErrorLabel_ = new QLabel(this);
    taskErrorLabel_->setWordWrap(true);
    taskErrorLabel_->setStyleSheet(QStringLiteral("color: #c53030;"));
    mainLayout->addWidget(taskErrorLabel_);

    connect(addTaskButton_,&QPushButton::clicked,this,[this](){
        emit createTaskRequested(taskTitleEdit_->text(), currentInputDueUtcMs());
    });
    connect(saveTaskButton_,&QPushButton::clicked,this,[this](){
        const std::optional<TaskItem> task = selectedTask();
        if(task.has_value()){
            emit editTaskRequested(task->id, taskTitleEdit_->text(), currentInputDueUtcMs());
        }
    });
    connect(toggleDoneButton_,&QPushButton::clicked,this,[this](){
        const std::optional<TaskItem> task = selectedTask();
        if(task.has_value()){
            emit toggleTaskDoneRequested(task->id, !task->done);
        }
    });
    connect(ackTaskButton_,&QPushButton::clicked,this,[this](){
        const std::optional<TaskItem> task = selectedTask();
        if(task.has_value() && task->dueUtcMs.has_value()){
            emit acknowledgeTaskRequested(task->id, *task->dueUtcMs);
        }
    });
    connect(deleteTaskButton_,&QPushButton::clicked,this,[this](){
        const std::optional<TaskItem> task = selectedTask();
        if(task.has_value()){
            emit removeTaskRequested(task->id);
        }
    });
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
    if(isMinimized()){
        showNormal(); //若面板被最小化，先还原为正常窗口
    }
    show();
    raise();
    activateWindow(); //激活窗口并让任务栏高亮提醒用户注意
}

void AssistantPanel::showTaskError(const QString& message){
    //仅展示红色错误说明，绝不清空输入框里的草稿，方便用户修改或重试
    taskErrorLabel_->setText(message);
}

void AssistantPanel::clearTaskError(){
    taskErrorLabel_->clear();
}

void AssistantPanel::clearTaskDraft(){
    //仅在新建待办真正提交落盘成功后调用，重置输入区
    taskTitleEdit_->clear();
    dueEnabledCheck_->setChecked(false);
}

void AssistantPanel::updatePendingDueSummary(const QList<TaskItem>& pendingTasks){
    if(pendingTasks.isEmpty()){
        pendingDueLabel_->clear();
        return;
    }

    //将所有已到期但尚未确认的任务标题用顿号拼成醒目摘要
    QStringList titles;
    for(const TaskItem& task : pendingTasks){
        titles.append(task.title);
    }
    pendingDueLabel_->setText(QStringLiteral("待确认提醒 (%1 条)：%2")
                                  .arg(pendingTasks.size())
                                  .arg(titles.join(QStringLiteral("、"))));
}

std::optional<TaskItem> AssistantPanel::selectedTask() const{
    if(!taskModel_ || !taskListView_){
        return std::nullopt;
    }

    const QModelIndex current = taskListView_->currentIndex();
    if(!current.isValid()){
        return std::nullopt;
    }
    return taskModel_->taskAt(current.row());
}

std::optional<qint64> AssistantPanel::currentInputDueUtcMs() const{
    //未勾选“启用提醒”时视为普通待办，返回空盒子 std::nullopt
    if(!dueEnabledCheck_ || !dueEnabledCheck_->isChecked()){
        return std::nullopt;
    }

    const QDateTime dt = dueDateTimeEdit_->dateTime();
    if(!dt.isValid()){
        return std::nullopt;
    }
    //界面选择的是本地日期时间，统一转为 UTC 毫秒时间戳交给业务层存储
    return dt.toUTC().toMSecsSinceEpoch();
}

void AssistantPanel::syncTaskEditorFromSelection(){
    const std::optional<TaskItem> task = selectedTask();

    //未选中任何行时，禁用依赖选中任务的 4 个按钮
    if(!task.has_value()){
        saveTaskButton_->setEnabled(false);
        toggleDoneButton_->setEnabled(false);
        toggleDoneButton_->setText(QStringLiteral("标记完成"));
        ackTaskButton_->setEnabled(false);
        deleteTaskButton_->setEnabled(false);
        return;
    }

    //选中具体任务后，按任务当前状态启用并刷新各操作按钮
    saveTaskButton_->setEnabled(true);
    toggleDoneButton_->setEnabled(true);
    toggleDoneButton_->setText(task->done ? QStringLiteral("取消完成") : QStringLiteral("标记完成"));
    //仅当任务未完成、存在提醒且尚未确认时，允许点击“确认提醒”
    ackTaskButton_->setEnabled(!task->done && task->hasDue() && !task->isAcknowledged());
    deleteTaskButton_->setEnabled(true);

    //将选中任务的内容回填至编辑区，便于直接改标题或改期
    taskTitleEdit_->setText(task->title);
    if(task->dueUtcMs.has_value()){
        dueEnabledCheck_->setChecked(true);
        dueDateTimeEdit_->setDateTime(QDateTime::fromMSecsSinceEpoch(*task->dueUtcMs).toLocalTime());
    }
    else{
        dueEnabledCheck_->setChecked(false);
    }
}

void AssistantPanel::setTaskModel(TaskListModel* model){
    taskModel_ = model;
    taskListView_->setModel(model);

    if(model == nullptr){
        syncTaskEditorFromSelection();
        return;
    }

    //在 setModel 之后获取 selectionModel，监听用户切换选中行
    if(QItemSelectionModel* selection = taskListView_->selectionModel()){
        connect(selection, &QItemSelectionModel::currentRowChanged, this,
                [this](const QModelIndex&, const QModelIndex&){
                    syncTaskEditorFromSelection();
                });
    }

    //监听模型整表重置、删行与当前行数据变更，保持编辑区与按钮状态同步
    connect(model, &QAbstractItemModel::modelReset, this, &AssistantPanel::syncTaskEditorFromSelection);
    connect(model, &QAbstractItemModel::rowsRemoved, this,
            [this](const QModelIndex&, int, int){
                syncTaskEditorFromSelection();
            });
    connect(model, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>&){
                const QModelIndex current = taskListView_->currentIndex();
                if(current.isValid() && current.row() >= topLeft.row() && current.row() <= bottomRight.row()){
                    syncTaskEditorFromSelection();
                }
            });

    syncTaskEditorFromSelection();
}



































