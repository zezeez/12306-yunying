#ifndef CORE_ANALYSIS_TRAIN_ROW_H
#define CORE_ANALYSIS_TRAIN_ROW_H

#include <QString>
#include <QStringList>
#include <QVector>

#include "core/domain/price_bucket.h"
#include "core/domain/train_description.h"
#include "core/domain/train_type_filter.h"
#include "core/protocol/stationcodemap.h"

namespace core {

// 一个席别单元格在表格里要显示成什么样。
// 这里只描述"事实"（文本、有没有票、能不能候补、票价多少），
// 具体用哪个颜色画、放在第几列由 app 层决定，
// core 不依赖 QBrush / QtWidgets，也不知道表格有第几列。
enum class SeatAvailability {
    Dash,      // "--"，该席别不存在或没有数据
    Available, // "有"
    NoneLeft,  // "无"
    Candidate, // "候补"
    Other      // 具体余票数字等，按橙色显示
};

struct TrainSeatCell {
    // 这一格属于哪个价格档位；表格把它翻译成列号。
    core::PriceBucket bucket = core::PriceBucket::Other;
    QString text;                               // DisplayRole 要写的余票文本
    SeatAvailability state = SeatAvailability::Dash;
    bool candidateAllowed = false;              // 该席别此刻可否候补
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

    // 转成"可选车次"值对象：选择键与展示文本都由 core 统一生成，
    // 界面不再自己拼车次串，也不再从展示文本反解析键位。
    TrainChoice choice() const;
};

// 一次查票的请求：既要哪些车次，也要哪些附加事实。
//
// 过去这里塞着 grabMode / flowBusy 两个界面瞬时状态，让 core 知道
// "界面上是不是在抢票"。现在改成 app 层显式声明本次需要什么：
//   wantExtras        —— 要不要算跨天历时、票价、加入已选车次这些额外项；
//                        抢票中不做这些（会拖慢抢票），由 app 层决定置 false。
//   wantBookableCount —— 要不要统计可预订车次数；抢票中不需要这个汇总。
// core 不再认识"抢票中"这个概念，只认识"这次要不要"。
struct TrainRowRequest {
    // 车型显隐：空过滤器 = 全部显示（旧版是 256 长 bool 向量，空向量等于全部隐藏，
    // 设置页还没构造时表格会全空）。
    core::TrainTypeFilter types;
    int startHour = 0;        // 出发时间过滤 [startHour, endHour)
    int endHour = 24;
    bool showPrice = false;   // MainWindow 的界面显示状态，经控制器注入
    // 过滤同城站：只作用于表格显示。开启时车次的出发站名与到达站名都必须
    // 与查询站名精确相等，否则隐藏（查“北京”时过滤掉北京南/北京西的车次）。
    // 两个查询站名任一为空时不启用，避免把表格整张清空。
    bool filterSameCityStation = false;
    QString fromStationName;
    QString toStationName;
    bool wantExtras = true;      // 是否计算跨天历时/票价/加入已选车次
    bool wantBookableCount = true; // 是否统计可预订车次数

    bool typeShown(int code) const
    {
        return code >= 0 && types.isVisible(QChar(ushort(code)));
    }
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
                                const TrainRowRequest &request);
};

} // namespace core

#endif // CORE_ANALYSIS_TRAIN_ROW_H
