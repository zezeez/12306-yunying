#ifndef CORE_SELECTION_SEAT_CHOICE_H
#define CORE_SELECTION_SEAT_CHOICE_H

#include <QString>

namespace core {

// 一次选座的冻结快照：座位/铺位偏好，作为查询发起时冻结的纯值。
//
// 它以前住在 app 层（app/state/selection_io.h），presenter 在回包后回 GUI
// 读它再投递下单命令——这正是「回包 → GUI → post 回网络线程」那条往返的
// 根因。下沉到 core 后由 MainWindow 在发起查询时随 AnalysisRequest 一起
// 冻结，网络线程据此直接组装下单命令，不再回读界面。app 层的 SeatChoice
// 保留为别名，界面读写的仍是同一份结构。
struct SeatChoice
{
    QString seats;
    int bedLow = 0;
    int bedMiddle = 0;
    int bedHigh = 0;
};

} // namespace core

#endif // CORE_SELECTION_SEAT_CHOICE_H
