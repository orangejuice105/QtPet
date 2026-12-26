#ifndef TASKLISTMODEL_H
#define TASKLISTMODEL_H

#include <optional>
#include <QAbstractListModel>
#include <QList>
#include <QString>
#include "tasks/taskitem.h"


class TaskListModel : public QAbstractListModel{
    Q_OBJECT
public:
    //自定义数据角色枚举
    enum Role { IdRole = Qt::UserRole + 1,
                TitleRole,
                DoneRole,
                HasDueRole,
                DueUtcMsRole,
                IsAcknowledgedRole,
                AckUtcMsRole,
                CreatedUtcMsRole };

    explicit TaskListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override; //返回行数
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override; //返回单元格数据

    void setTasks(const QList<TaskItem>& tasks); //整表重置加载
    void onTaskInserted(const TaskItem& task); //响应新增
    void onTaskUpdated(const TaskItem& task); //响应更新
    void onTaskRemoved(const QString& id); //响应删除

    std::optional<TaskItem> taskAt(int row) const; //按行号安全取任务
    int rowOfId(const QString& id) const; //按稳定 ID 查行号

private:
    QList<TaskItem> items_; //已提交待办内存投影列表
    static QString formatDisplayText(const TaskItem& task); //格式化列表展示文字（内部助手）
};


#endif // TASKLISTMODEL_H
