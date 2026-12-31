#ifndef APP_UI_SELECTIONPANEL_H
#define APP_UI_SELECTIONPANEL_H

#include <QMap>
#include <QObject>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QLabel>

#include "app/state/selection_io.h"
#include "core/domain/train_description.h"
#include "core/domain/train_identify_key.h"

namespace net { class NetworkExecutor; }
class IQueryService;
class IPassengerService;
class IOrderFlowService;
class ConfigData;
namespace core { class ConfigService; }
class QWidget;
class QResizeEvent;

// 清单值标签：文本过长时按当前列宽省略显示，全文保留在 tooltip。
// 普通 QLabel 既不裁剪也不省略，选中多项后文字会溢出到第 3 列，
// 把「编辑」按钮盖住——按钮几何没变所以仍可点击，只是看不见。
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(const QString &text = QString(), QWidget *parent = nullptr);
    // 保存全文并按当前宽度重新省略；tooltip 同时保留完整文本（以及 setHint 的说明）。
    void setElidedText(const QString &text);
    // M21：追加操作说明到 tooltip，不覆盖完整文本（旧代码直接 setToolTip 导致看不到全文）。
    void setHint(const QString &hint);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyElide();
    void updateTooltip();
    QString m_fullText;
    QString m_hint;
};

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
    explicit SelectionPanel(net::NetworkExecutor *executor, IQueryService *query, IPassengerService *passenger, IOrderFlowService *orderFlow,
                            const ConfigData *config, core::ConfigService &configService,
                            QWidget *dialogParent, QObject *parent = nullptr);

    // 清单项未选文案："未选择（可选 N）"，N 为该项的可选总数。清单里
    // 乘车人/车次/席别/选座四项未选时共用这条文案，规则集中在此处，避免
    // 四项各写一份漂移。纯函数，便于独立验证。
    static QString checklistUnselectedText(int total)
    {
        return QObject::tr("未选择（可选 %1）").arg(total);
    }

    // 选座/铺摘要文案：未选座显示"未选择（可选 N）"（N 为乘车人数，使其随
    // 人数变化可见），已选显示"已选 x/N"。纯函数，便于独立验证三种状态。
    static QString seatTipsText(int selected, int total)
    {
        return selected == 0
            ? checklistUnselectedText(total)
            : QObject::tr("已选 %1/%2").arg(selected).arg(total);
    }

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
    // L69：用本轮可预订/可见车次整体替换可选集合（保留已选）。
    void replaceKnownTrains(const QList<core::TrainChoice> &choices);
    void finishAddingTrains();
    void selectTrain(const core::TrainIdentifyKey &trainKey);
    void unselectTrain(const core::TrainIdentifyKey &trainKey);
    void selectAllTrains();
    void clearSelectedTrains();
    // 换查询条件：显式清空已选车次与车次号映射并广播。
    void clearForQueryChange();
    // 注销/会话失效：清掉上一账号在弹窗与选择模型里的全部残留。
    void clearForSessionChange();
    app::SeatChoice seatChoice(QChar seatType) const;
    QMap<QString, QString> trainNoMap() const;

    void setUp();
    // 抢票校验失败时高亮对应行并打开其编辑面板，field 为 passenger/train/seat。
    void focusField(const QString &field);
    void clearFieldErrors();
    // P1-4：一次标红全部缺失项（fields 同 focusField 的字段命名）。
    void markMissing(const QStringList &fields);

    // 设置页改了候补/支付开关后由外部调用：清单只重读配置刷新状态文字。
    void refreshOptionalState();

signals:
    // 清单里的「编辑」只提出“打开哪页设置”的意图，具体对话框由主窗口决定。
    void settingsPageRequested(const QString &pageKey);

private slots:
    void refreshSeatTips();
    // 把选择模型里的实际姓名/车次/席别合成行内摘要，必填项为空时直接可见。
    void refreshSummaries();
    void refreshOptionalSummaries();
    void pushSelectedPassengersToNet();

private:
    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    IPassengerService *m_passenger = nullptr;
    IOrderFlowService *m_orderFlow = nullptr;
    core::ConfigService *m_configService = nullptr;
    QWidget *m_widget = nullptr;
    SelectionModel *m_selectionModel = nullptr;
    PassengerDialog *m_passengerDialog = nullptr;
    TrainNoDialog *m_trainNoDialog = nullptr;
    SeatTypeDialog *m_seatTypeDialog = nullptr;
    SeatDialog *m_seatDialog = nullptr;
    ElidedLabel *m_passengerTips = nullptr;
    ElidedLabel *m_trainTips = nullptr;
    ElidedLabel *m_seatTypeTips = nullptr;
    ElidedLabel *m_seatTips = nullptr;
    ElidedLabel *m_candidateStatus = nullptr;
    ElidedLabel *m_payStatus = nullptr;
    bool m_passengerPushPending = false;
    // 对话框 → 模型同步期间屏蔽模型 → 对话框的重绘，防止回灌。
    bool m_syncingSeatFromDialog = false;
};

#endif // APP_UI_SELECTIONPANEL_H
