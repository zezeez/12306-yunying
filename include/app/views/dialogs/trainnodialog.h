#ifndef TRAINNODIALOG_H
#define TRAINNODIALOG_H

#include <QDialog>
#include <QList>
#include <QMap>
#include <QSet>

#include "app/views/widgets/doublelistwidget.h"
#include "core/domain/train_description.h"

class SelectionModel;
class ConfigData;
class QLabel;
class QRadioButton;
class QTimeEdit;
class QTimer;
namespace core { class ConfigService; }

// 车次选择对话框：SelectionModel 的一份视图。
//
// H4 之前这里公开 trainSet / trainNoMap / dListWidget，等于把"已选什么"
// 又存了一份在控件和临时字段里；换查询条件时主窗口只清了左侧，右侧与
// 模型里的已选车次就分叉了。现在所有状态都在模型里，对话框只渲染快照，
// 用户操作只调用模型的写入口，外部一律不再抓对话框读状态。
class TrainNoDialog : public QDialog
{
    Q_OBJECT
public:
    TrainNoDialog(SelectionModel *selection, const ConfigData *config,
                  core::ConfigService &configService, QWidget *parent = nullptr);
    ~TrainNoDialog();
    void setUp();
    void updateSelectedTips(int leftCount, int rightCount);
    // 判断依据是车次身份（core::TrainIdentifyKey），不是展示文本。
    bool hasTrain(const core::TrainIdentifyKey &trainKey) const;
    // 加入"可选车次"：键与展示文本都由 core 生成，对话框不拼串。
    void addTrain(const core::TrainChoice &choice);
    void addTrainFinish();
    void addSelectedTrain(const core::TrainIdentifyKey &trainKey);
    void removeSelectedTrain(const core::TrainIdentifyKey &trainKey);
    void addSelectedTrainAll();
    void clearSelectedTrain();
    void enterGrabTicketMode();
    void exitGrabTicketMode();
    // 可选车次总数（左列未选 + 右列已选），供清单显示"未选择（可选 N）"。
    int candidateCount() const;

signals:
    // 选中变化只报"显示什么"，标签由主窗口写：对话框不再反向依赖 MainWindow。
    void selectedTipsChanged(const QString &tips);

private:
    // 模型变化 → 按快照重建两侧列表；重建期间抑制回写，避免信号环路。
    // 若这次变化是本对话框经 syncSelection 发起的，直接跳过：右列本来就是
    // 写入源，不需要按快照反灌自己；其余订阅者仍照常收到 selectionChanged。
    void renderFromSnapshot();
    // 用户在控件里移动条目 → 把右侧顺序写回模型。
    void syncSelection();

    SelectionModel *m_selection = nullptr;
    DoubleListWidget *m_list = nullptr;
    bool m_rendering = false;
    // syncSelection 写模型期间置位，标记"本轮变化的通知源是自己"。
    bool m_selfUpdating = false;
    // 上一次渲染用到的车次数据。selectionChanged 也会因乘客/席别/座位等变化
    // 发出，但那些不影响这两列的内容；指纹相同就跳过全量重绘。
    QMap<core::TrainIdentifyKey, QString> m_lastKnownTrains;
    QList<core::TrainIdentifyKey> m_lastTrains;
    QSet<core::TrainIdentifyKey> m_lastTrainSet;
    bool m_hasRendered = false;

    // 配置由调用方注入，对话框不再自取全局单例。
    const ConfigData *m_config = nullptr;
    core::ConfigService &m_configService;
    QRadioButton *m_timeRangeRb = nullptr;
    QTimeEdit *m_timeEdit1 = nullptr;
    QTimeEdit *m_timeEdit2 = nullptr;
    QLabel *m_windowHint = nullptr;
    QTimer *m_windowHintTimer = nullptr;
    QLabel *m_lockHint = nullptr;   // L60：抢票中锁定与策略下一轮生效说明
};

#endif // TRAINNODIALOG_H
