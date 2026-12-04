#ifndef TRAINNODIALOG_H
#define TRAINNODIALOG_H

#include <QDialog>
#include <QStandardItemModel>
#include <QListWidget>
#include <QPushButton>
#include <QSet>
#include <QMap>
#include "app/views/widgets/doublelistwidget.h"
#include "core/domain/train_description.h"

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
    // 判断依据是车次身份（core::TrainIdentifyKey），不是展示文本：
    // 展示文本带时刻，会变；身份是三个字段，不会。
    bool hasTrain(const core::TrainIdentifyKey &trainKey) const;
    // 加入"未选中车次"列表：键与展示文本都由 core 生成，对话框不拼串。
    void addTrain(const core::TrainChoice &choice);
    void addTrainFinish();
    // 按键在两侧之间移动条目。
    void addSelectedTrain(const core::TrainIdentifyKey &trainKey);
    void removeSelectedTrain(const core::TrainIdentifyKey &trainKey);
    void addSelectedTrainAll();
    void clearSelectedTrain();
    void clearUnSelectedTrain();
    const QSet<core::TrainIdentifyKey> &getAllTrainSet() const;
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
    // 已知车次的身份集合（core::TrainIdentifyKey）。
    QSet<core::TrainIdentifyKey> trainSet;
    // 车次号 → 12306 内部车次编号（请求参数用）。
    // 注意这一维是"车次号"，不是上面的身份键：同一车次号可能对应不同的
    // 起讫站，身份键才是区分它们的。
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
