#ifndef CORE_ORDERFLOW_ROUND_STATE_H
#define CORE_ORDERFLOW_ROUND_STATE_H

#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace core::orderflow {

// 一轮订单流程内的暂存。随 Begin 创建、随终态销毁。
//
// 这些值全部由本轮的回包产生（排队等待、查询等待时间正文、选座/选铺能力），
// 上一轮的残留绝不能漏进下一轮：以前它们是实现类上的成员，进程内一直活着，
// 第二轮开始时如果某个分支没重新赋值，读到的就是上一轮的旧值。
struct OrderRoundState
{
    // 排队等待：剩余秒数与下一次查询等待时间的触发点。
    int waitTime = 0;
    int nextRequestOrderStatusTime = 0;
    // 查询等待时间的回包正文（orderId / waitTime / msg 等）。
    QVariantMap waitOrderInfo;
    // 校验订单回包给出的选座/选铺能力与座位号。
    bool canChooseSeats = false;
    bool canChooseBeds = false;
    bool isCanChooseMid = false;
    QString chooseSeat;
};

// 一轮候补流程内的暂存。随 Begin/Resume 创建、随终态销毁。
struct CandidateRoundState
{
    // 需要轮询改签日期的备选日期。
    QStringList pendingCandidateDates;
    // 服务端候补截止时间档位的就近修正结果；-1 表示沿用用户配置。
    int endMinutesOverride = -1;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_ROUND_STATE_H
