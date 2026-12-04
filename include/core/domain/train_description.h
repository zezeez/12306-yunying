#ifndef CORE_DOMAIN_TRAIN_DESCRIPTION_H
#define CORE_DOMAIN_TRAIN_DESCRIPTION_H

#include <QString>

#include "core/domain/train_identify_key.h"

namespace core {

// 车次描述分成两件事：
//
//   * 身份（选择键）——结构化的 core::TrainIdentifyKey，相等性由字段比较得出；
//   * 展示文本——给人看的字符串，随时可以改。
//
// 过去身份也是一个拼出来的字符串，于是同一个串既当展示文本又当主键：
// 界面把展示文本按空格切开再拼键，右括号被吃掉，拼出来的串与算法用的串
// 永远不相等，用户勾选的车次对选车算法完全不可见。现在身份与展示彻底分开，
// 键不再依赖任何拼接格式，也不再需要反解析回字段。

// 展示文本的公共部分："G1 (北京南 上海虹桥"。
QString trainLabelBody(const QString &trainCode, const QString &fromStation, const QString &toStation);

// 列表展示用："G1 (北京南 上海虹桥 08:00-12:30 04:30)"。
QString trainLabelWithTime(const QString &trainCode, const QString &fromStation, const QString &toStation,
                           const QString &startTime, const QString &arriveTime, const QString &spendTime);

// 结构化身份的可读文本："G1 (北京南 上海虹桥)"。
// 只用于展示与日志，不参与任何相等性判断。
QString trainKeyText(const TrainIdentifyKey &key);

// 车次身份（选择键）：结构化值对象。
// 全项目只能通过它生成车次身份，禁止各处手工拼接或反解析。
TrainIdentifyKey trainLabel(const QString &trainCode, const QString &fromStation, const QString &toStation);

// 一个"可以选的车次"：车次号、起讫站、时刻与 12306 内部编号。
//
// 选择键（label）与展示文本（displayLabel）都由这里生成，界面只负责显示。
struct TrainChoice {
    QString code;        // 车次号，如 G1
    QString from;        // 出发站名
    QString to;          // 到达站名
    QString startTime;   // 出发时刻
    QString arriveTime;  // 到达时刻
    QString duration;    // 历时，如 04:30
    QString trainNo;     // 12306 内部车次编号（请求参数用）

    // 选择键：与 core::trainLabel 同源，算法与界面用的是同一个值。
    TrainIdentifyKey label() const { return trainLabel(code, from, to); }
    // 展示文本：给人看的，可以随时变；选择键不会。
    QString displayLabel() const
    {
        return trainLabelWithTime(code, from, to, startTime, arriveTime, duration);
    }
};

} // namespace core

#endif // CORE_DOMAIN_TRAIN_DESCRIPTION_H
