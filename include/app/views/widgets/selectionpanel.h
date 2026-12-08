#ifndef APP_UI_SELECTIONPANEL_H
#define APP_UI_SELECTIONPANEL_H

#include <QMap>
#include <QObject>
#include <QList>
#include <QSet>
#include <QStringList>

#include "app/state/selection_io.h"
#include "core/domain/train_description.h"
#include "core/domain/train_identify_key.h"

namespace net { class NetworkExecutor; }
class IQueryService;
class IOrderFlowService;
class ConfigData;
namespace core { class ConfigService; }
class QLabel;
class QWidget;

class SelectionModel;
class PassengerDialog;
class TrainNoDialog;
class SeatTypeDialog;
class SeatDialog;

// 乘车人/车次/席别/座位这一个“选择区”的容器：
// 四个对话框、四个「已选 x/y」标签、选择结果与“变化后推给网络线程”的联动都归它。
// 主窗口只负责把它放进布局，不再持有这些控件。
class SelectionPanel : public QObject
{
    Q_OBJECT
public:
    explicit SelectionPanel(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow,
                            const ConfigData *config, core::ConfigService &configService,
                            QWidget *dialogParent, QObject *parent = nullptr);

    QWidget *widget() const { return m_widget; }
    SelectionModel *selection() const;

    // 只读选择结果：布局与查询/抢票逻辑从这里取，不再反向问对话框。
    const QStringList &passengers() const;
    const QList<QString> &seatTypes() const;
    const QList<core::TrainIdentifyKey> &trainList() const;
    const QSet<core::TrainIdentifyKey> &trainSet() const;

    PassengerDialog *passengerDialog() const;
    TrainNoDialog *trainNoDialog() const;
    SeatTypeDialog *seatTypeDialog() const;
    SeatDialog *seatDialog() const;

    // presenter/表格只通过下面这些窄接口读写选择区，不直接抓对话框指针，
    // 也不再直接读写对话框里的 trainSet / trainNoMap。
    bool hasTrain(const core::TrainIdentifyKey &trainKey) const;
    void autoAddTrain(const core::TrainChoice &choice);
    void addTrains(const QList<core::TrainChoice> &choices);
    void finishAddingTrains();
    void selectTrain(const core::TrainIdentifyKey &trainKey);
    void unselectTrain(const core::TrainIdentifyKey &trainKey);
    void selectAllTrains();
    void clearSelectedTrains();
    // 换查询条件：显式清空已选车次与车次号映射并广播。
    void clearForQueryChange();
    app::SeatChoice seatChoice(QChar seatType) const;
    QMap<QString, QString> trainNoMap() const;

    void setUp();
    // 抢票校验失败时高亮对应行并打开其编辑面板，field 为 passenger/train/seat。
    void focusField(const QString &field);
    void clearFieldErrors();

private slots:
    void refreshSeatTips();
    // 把选择模型里的实际姓名/车次/席别合成行内摘要，必填项为空时直接可见。
    void refreshSummaries();
    void pushSelectedPassengersToNet();

private:
    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    IOrderFlowService *m_orderFlow = nullptr;
    QWidget *m_widget = nullptr;
    SelectionModel *m_selectionModel = nullptr;
    PassengerDialog *m_passengerDialog = nullptr;
    TrainNoDialog *m_trainNoDialog = nullptr;
    SeatTypeDialog *m_seatTypeDialog = nullptr;
    SeatDialog *m_seatDialog = nullptr;
    QLabel *m_passengerTips = nullptr;
    QLabel *m_trainTips = nullptr;
    QLabel *m_seatTypeTips = nullptr;
    QLabel *m_seatTips = nullptr;
    bool m_passengerPushPending = false;
};

#endif // APP_UI_SELECTIONPANEL_H
