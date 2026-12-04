#ifndef CORE_DOMAIN_TRAIN_DESCRIPTION_H
#define CORE_DOMAIN_TRAIN_DESCRIPTION_H

#include <QString>

namespace core {

// 车次描述的公共部分："G1 (北京南 上海虹桥"。
// 选择键在它后面补一个右括号，展示文本在它后面补时刻——两者说的是同一趟车，
// 界面因此可以确认"展示的那条"与"选中的那条"是同一趟。
QString trainLabelBody(const QString &trainCode, const QString &fromStation, const QString &toStation);

// 车次标识："G1 (北京南 上海虹桥)"。
// 这个字符串同时是冻结车次表、已选车次集合、车次索引表的主键，
// 所以全项目只能通过这两个函数生成，禁止各处手工拼接（历史上漏过右括号）。
QString trainLabel(const QString &trainCode, const QString &fromStation, const QString &toStation);

// 列表展示用："G1 (北京南 上海虹桥 08:00-12:30 04:30)"。
QString trainLabelWithTime(const QString &trainCode, const QString &fromStation, const QString &toStation,
                           const QString &startTime, const QString &arriveTime, const QString &spendTime);

// 一个"可以选的车次"：车次号、起讫站、时刻与 12306 内部编号。
//
// 选择键（label）与展示文本（displayLabel）都由这里生成，界面只负责显示。
// 以前界面把展示文本按空格切开再拼键，右括号被吃掉，拼出来的
// "G1 (北京南 上海虹桥" 与算法用的 "G1 (北京南 上海虹桥)" 永远不相等，
// 用户勾选的车次对选车算法完全不可见。现在键由结构化字段生成，
// 不再从展示文本反解析。
struct TrainChoice {
    QString code;        // 车次号，如 G1
    QString from;        // 出发站名
    QString to;          // 到达站名
    QString startTime;   // 出发时刻
    QString arriveTime;  // 到达时刻
    QString duration;    // 历时，如 04:30
    QString trainNo;     // 12306 内部车次编号（请求参数用）

    // 选择键：与 core::trainLabel 同源，算法与界面用的是同一个串。
    QString label() const { return trainLabel(code, from, to); }
    // 展示文本：给人看的，可以随时变；选择键不会。
    QString displayLabel() const
    {
        return trainLabelWithTime(code, from, to, startTime, arriveTime, duration);
    }
};

} // namespace core

#endif // CORE_DOMAIN_TRAIN_DESCRIPTION_H
