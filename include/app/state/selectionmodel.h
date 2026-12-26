#ifndef APP_UI_SELECTIONMODEL_H
#define APP_UI_SELECTIONMODEL_H

#include <QChar>
#include <QList>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include "app/state/selection_io.h"
#include "core/domain/passenger.h"
#include "core/domain/train_description.h"
#include "core/domain/train_identify_key.h"

// 用户当前选择的不可变快照。
//
// 这是界面层"选了什么"的完整集合：乘车人、席别、已选车次、可选车次及其
// 展示文本、车次号映射、座位/铺位。任何读取方拿到的都是同一份值，
// 不允许再回到对话框里临时读一个字段——那样换查询条件后就会出现
// "模型说没选、对话框里还留着"的分叉。
struct SelectionSnapshot
{
    QStringList passengers;                         // 展示串视图（name(typeName)）
    QList<core::Passenger> passengerItems;          // 结构化身份，判等走 Passenger::operator==
    QList<QString> seatTypes;
    QList<core::TrainIdentifyKey> trains;                    // 已选，保持顺序
    QSet<core::TrainIdentifyKey> trainSet;                   // 已选，快速查找
    QMap<core::TrainIdentifyKey, QString> knownTrains;       // 本次查询可选车次 → 展示文本
    QMap<QString, QString> trainNoMap;                       // 车次号 → 12306 内部编号
    QMap<QChar, app::SeatChoice> seatChoices;                // 席别代码 → 选座/铺结果
};

// 界面层「用户当前选了什么」的唯一来源。
//
// 对话框只渲染这份模型、只通过这里的方法改它；查询条件变化时由服务
// 显式清空车次相关状态并广播 changed()，不再依赖列表控件的计数信号。
class SelectionModel : public QObject
{
    Q_OBJECT
public:
    explicit SelectionModel(QObject *parent = nullptr);

    const QStringList &passengers() const;
    const QList<core::Passenger> &passengerItems() const;
    const QList<QString> &seatTypes() const;
    const QList<core::TrainIdentifyKey> &trainList() const;
    const QSet<core::TrainIdentifyKey> &trainSet() const;
    const QMap<core::TrainIdentifyKey, QString> &knownTrains() const;
    const QMap<QString, QString> &trainNoMap() const;
    app::SeatChoice seatChoice(QChar seatType) const;
    SelectionSnapshot snapshot() const;

    // 批量填充时抑制逐条通知，结束时统一发一次，避免刷新表格时 O(n²) 重绘。
    void beginBatch();
    void endBatch();

public slots:
    // 结构化入口：对话框从列表 KeyRole 读出 Passenger 后写这里；展示串是派生视图。
    void setPassengers(const QList<core::Passenger> &passengers);
    // 兼容入口：只有名字的旧调用方（含测试）走这里，合成的身份只带姓名。
    void setPassengers(const QStringList &names);
    void setSeatTypes(const QList<QString> &seatTypes);
    void setTrains(const QList<core::TrainIdentifyKey> &trainList,
                   const QSet<core::TrainIdentifyKey> &trainSet);
    // 一次加入一趟可选车次：展示文本与车次号映射同时进来。
    void addKnownTrain(const core::TrainChoice &choice);
    // L69：按本轮 listable 结果整体替换可选车次集合，剔除已不在结果中的旧候选，
    // 不改动已选集合（本轮消失的已选车次保留并在视图标灰“本轮无此车次”）。
    void replaceKnownTrains(const QList<core::TrainChoice> &choices);
    void selectTrains(const QList<core::TrainIdentifyKey> &keys);
    void unselectTrains(const QList<core::TrainIdentifyKey> &keys);
    void selectAllKnownTrains();
    void clearSelectedTrains();
    void setSeatChoice(QChar seatType, const app::SeatChoice &choice);
    // 换站/换日期：显式清空右侧选择与本次查询的车次映射，并广播。
    void clearForNewQuery();
    // 注销/会话失效：清空上一账号的乘车人、席别、车次与选座全部选择状态。
    void clearForSessionChange();

signals:
    void passengersChanged();
    void seatTypesChanged();
    void trainsChanged();
    void knownTrainsChanged();
    void seatChoicesChanged();
    // 任意一次变化：对话框按快照重绘，不再靠控件计数信号推断。
    void selectionChanged();

private:
    enum DirtyFlag {
        DirtyNone = 0,
        DirtyPassengers = 1,
        DirtySeatTypes = 2,
        DirtyTrains = 4,
        DirtyKnown = 8,
        DirtySeats = 16,
    };
    void markDirty(int flag);
    void flushDirty();

    QList<core::Passenger> m_passengerItems;        // 唯一身份来源
    QStringList m_passengers;                       // 派生展示串，供摘要/抢票提示与旧的按名接口使用
    QList<QString> m_seatTypes;
    QList<core::TrainIdentifyKey> m_trainList;
    QSet<core::TrainIdentifyKey> m_trainSet;
    QMap<core::TrainIdentifyKey, QString> m_knownTrains;
    QMap<QString, QString> m_trainNoMap;
    QMap<QChar, app::SeatChoice> m_seatChoices;
    int m_batchDepth = 0;
    int m_dirty = DirtyNone;
};

#endif // APP_UI_SELECTIONMODEL_H
