#ifndef CORE_ANALYSIS_TRAIN_ROW_H
#define CORE_ANALYSIS_TRAIN_ROW_H

#include <QString>
#include <QStringList>
#include "core/domain/train_type_filter.h"
#include "core/protocol/stationcodemap.h"
#include <QVector>

namespace core {

// 一个席别单元格在表格里要显示成什么样。
// 这里只描述"事实"（文本、有没有票、能不能候补、票价多少），
// 具体用哪个颜色画由 app 层决定，core 不依赖 QBrush / QtWidgets。
enum class SeatAvailability {
    Dash,      // "--"，该席别不存在或没有数据
    Available, // "有"
    NoneLeft,  // "无"
    Candidate, // "候补"
    Other      // 具体余票数字等，按橙色显示
};

struct TrainSeatCell {
    int column = 0;                             // TrainTableColumnEnum
    QString text;                               // DisplayRole 要写的余票文本
    SeatAvailability state = SeatAvailability::Dash;
    bool candidateAllowed = false;              // CANCANDIDATE 位
    bool hasText = false;                       // false 表示这一列只有票价（不覆盖显示文本）
    bool hasPrice = false;
    double price = 0.0;
    bool showPrice = false;                     // 用户此刻选择的是"显示票价"
};

struct TrainRow {
    QString trainCode;        // ESTATIONTRAINCODE，列里显示的车次
    QString trainNo;          // ETRAINNO，内部编号/请求参数
    QString fromStationName;
    QString toStationName;
    QString fromStationCode;  // EFROMSTATIONTELECODE
    QString toStationCode;    // ETOSTATIONTELECODE
    bool fromIsStart = false; // 出发站就是始发站（表格里画圆点）
    bool toIsEnd = false;     // 到达站就是终点站
    QString startTime;
    QString arriveTime;
    QString duration;         // ESPENDTIME，如 "04:30"
    int spendDays = -1;       // 跨天天数；-1 表示本次不更新（抢票中不计算）
    QString remark;           // 备注列文本（已去掉尾部的 <br/> 和 "起售"）
    bool remarkShowsButton = true;
    bool invalid = false;     // 运行图调整，只能看不能订
    bool fuxing = false;      // 复兴号
    bool zineng = false;      // 智能列车
    bool donggan = false;     // 动感号
    bool listable = false;    // 是否加入"已选车次"下拉列表
    QVector<TrainSeatCell> seats;
};

struct TrainFilter {
    // 车型显隐：空过滤器 = 全部显示（旧版是 256 长 bool 向量，空向量等于全部隐藏，
    // 设置页还没构造时表格会全空）。
    core::TrainTypeFilter types;
    int startHour = 0;        // 出发时间过滤 [startHour, endHour)
    int endHour = 24;
    bool showPrice = false;   // MainWindow 的界面显示状态，经控制器注入
    // 以下两个是"抢票中/有流程在跑"的界面瞬时状态。core 用它们决定是否计算
    // 跨天历时、票价、汇总日志这些额外项（抢票中做这些会拖慢抢票）。
    // 它们确实是 UI 策略泄漏进 core 的已知债务：正确做法是 app 侧传一个
    // "本次展示需要哪些附加事实"的请求，而不是把抢票状态塞进数据转换。见
    // docs/REFACTOR_PLAN.md 第 3 批。
    bool grabMode = false;    // m_grab->isGrabbing()：抢票中
    bool flowBusy = false;    // isTicketFlowBusy()：有流程在跑

    bool typeShown(int code) const
    {
        return code >= 0 && types.isVisible(QChar(ushort(code)));
    }
    // 跨天历时、票价、加入已选车次、汇总日志只在空闲时做，抢票中做这些会拖慢抢票。
    bool computeExtras() const { return !grabMode && !flowBusy; }
};

struct TrainRowResult {
    QVector<TrainRow> rows;
    QVector<TrainRow> invalidRows;  // 运行图调整的车次，排在最后
    int totalCount = 0;             // 服务器返回的车次数
    int shownCount = 0;             // 通过类型/时间过滤后剩下的车次数（含无效车次）
    int bookableCount = 0;          // ECANWEBBUY == "Y" 的数量
};

// 把 12306 的余票响应行翻译成"表格行"。
// 这段逻辑以前埋在 MainWindow::updateTableView 里（约 340 行），现在入口是
// TrainTableController::present()。一半是纯数据处理、一半是 QStandardItemModel
// 写入；拆开后前者可单测。
class TrainRowBuilder {
public:
    static TrainRowResult build(const QVector<QStringList> &trains,
                                const core::StationCodeMap &stationMap,
                                const TrainFilter &filter);
};

} // namespace core

#endif // CORE_ANALYSIS_TRAIN_ROW_H
