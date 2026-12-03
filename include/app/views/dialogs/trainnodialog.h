#ifndef TRAINNODIALOG_H
#define TRAINNODIALOG_H

#include <QDialog>
#include <QStandardItemModel>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QMap>
#include "app/views/widgets/doublelistwidget.h"

class SelectionModel;
class ConfigData;

class TrainNoDialog : public QDialog
{
    Q_OBJECT
public:
    TrainNoDialog(SelectionModel *selection, ConfigData *config, QWidget *parent = nullptr);
    ~TrainNoDialog();
    void setUp();
    void updateSelectedTips(int leftCount, int rightCount);
    bool hasTrain(const QString &trainInfo);
    void addTrain(const QString &trainInfo, const QString &trainNo);
    void addTrainFinish();
    void addSelectedTrain(const QString &trainInfo);
    void removeSelectedTrain(const QString &trainInfo);
    void addSelectedTrainAll();
    void clearSelectedTrain();
    void clearUnSelectedTrain();
    const QSet<QString> &getAllTrainSet() const;
    const QMap<QString, QString> &getTrainNoMap() const;
    void setSelectedTrainNo();
    void setUnselectedTrainNo();
    void moveUpTrain();
    void moveDownTrain();
    void enterGrabTicketMode();
    void exitGrabTicketMode();

signals:
    // 选中变化只报"显示什么"，标签由主窗口写：对话框不再反向依赖 MainWindow。
    void selectedTipsChanged(const QString &tips);

public:
    QSet<QString> trainSet;
    QMap<QString, QString> trainNoMap;
    DoubleListWidget *dListWidget;

private:
    // 列表变化时把结果写进选择模型；主窗口不再反向查询本对话框。
    void syncSelection();

    SelectionModel *m_selection = nullptr;

    // 配置由调用方注入，对话框不再自取全局单例。
    ConfigData *m_config = nullptr;
};

#endif // TRAINNODIALOG_H
