#include "tasklistmodel.h"
#include <QDateTime>

TaskListModel::TaskListModel(QObject* parent) : QAbstractListModel(parent) {}

int TaskListModel::rowCount(const QModelIndex& parent) const{
    //如果拿到有效父节点
    if(parent.isValid()){
        return 0;
    }

    return static_cast<int>(items_.size());
}

QVariant TaskListModel::data(const QModelIndex& index, int role) const{
    if (!index.isValid() || index.row() < 0 || index.row() >= items_.size() || index.column() != 0) {
        return {};
    }

    //取出该行任务引用
    const TaskItem& item = items_.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        return formatDisplayText(item);
    case IdRole:
        return item.id;
    case TitleRole:
        return item.title;
    case DoneRole:
        return item.done;
    case HasDueRole:
        return item.hasDue();
    case DueUtcMsRole:
        return item.dueUtcMs.has_value() ? QVariant(*item.dueUtcMs) : QVariant();
    case IsAcknowledgedRole:
        return item.isAcknowledged();
    case AckUtcMsRole:
        return item.ackUtcMs.has_value() ? QVariant(*item.ackUtcMs) : QVariant();
    case CreatedUtcMsRole:
        return item.createdUtcMs;
    default:
        return {};
    }
}

std::optional<TaskItem> TaskListModel::taskAt(int row) const{
    if(row < 0 || row >= items_.size()){
        return std::nullopt;
    }
    return items_.at(row);
}

int TaskListModel::rowOfId(const QString& id) const{
    for(int i = 0;i < items_.size();i++){
        if(items_.at(i).id == id){
            return i;
        }
    }
    return -1;
}

QString TaskListModel::formatDisplayText(const TaskItem& task){
    //前缀
    const QString prefix = task.done ? QStringLiteral("[已完成] ") : QStringLiteral("[ ] ");

    QString text = prefix + task.title;

    //如果设了提醒
    if(task.dueUtcMs.has_value()){
        //把数据库里的 UTC 毫秒转成本地“月-日 时:分”
        const QString dueText = QDateTime::fromMSecsSinceEpoch(*task.dueUtcMs).toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
        text += QStringLiteral(" · 提醒 ") + dueText;

        //如果点过确认
        if(task.isAcknowledged()){
            text += QStringLiteral(" (已确认)");
        }
    }
    return text;
}

void TaskListModel::setTasks(const QList<TaskItem>& tasks){
    beginResetModel();
    items_ = tasks;
    endResetModel();
}

void TaskListModel::onTaskInserted(const TaskItem& task){
    //防止重复
    if(rowOfId(task.id) >= 0){
        onTaskUpdated(task);
        return;
    }

    //算插入行号
    int insertRow = static_cast<int>(items_.size());
    for(int i = 0;i < items_.size();i++){
        if(items_.at(i).createdUtcMs > task.createdUtcMs || (items_.at(i).createdUtcMs == task.createdUtcMs && items_.at(i).id > task.id)){
            insertRow = i;
            break;
        }
    }

    beginInsertRows(QModelIndex(),insertRow,insertRow);
    items_.insert(insertRow,task);
    endInsertRows();
}

void TaskListModel::onTaskUpdated(const TaskItem& task){
    //查行号
    const int row = rowOfId(task.id);
    if(row < 0)return;


    //拿旧值
    const TaskItem& oldItem = items_.at(row);
    QList<int> changedRoles;
    if(oldItem.title != task.title)changedRoles.append(TitleRole);
    if(oldItem.done != task.done)changedRoles.append(DoneRole);
    if(oldItem.hasDue() != task.hasDue())changedRoles.append(HasDueRole);
    if(oldItem.dueUtcMs != task.dueUtcMs)changedRoles.append(DueUtcMsRole);
    if(oldItem.isAcknowledged() != task.isAcknowledged())changedRoles.append(IsAcknowledgedRole);
    if(oldItem.ackUtcMs != task.ackUtcMs)changedRoles.append(AckUtcMsRole);
    if(oldItem.createdUtcMs != task.createdUtcMs)changedRoles.append(CreatedUtcMsRole);

    //没变就不发信号
    if(changedRoles.isEmpty())return;

    if(formatDisplayText(oldItem) != formatDisplayText(task)){
        changedRoles.append(Qt::DisplayRole);
    }

    //先改投影再发信号
    items_[row] = task;
    const QModelIndex modelIndex = index(row, 0);
    emit dataChanged(modelIndex, modelIndex, changedRoles);
}

void TaskListModel::onTaskRemoved(const QString& id){
    const int row = rowOfId(id);
    if(row < 0)return;

    beginRemoveRows(QModelIndex(), row, row);
    items_.removeAt(row);
    endRemoveRows();
}
























