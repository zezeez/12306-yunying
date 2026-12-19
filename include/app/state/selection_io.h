#ifndef APP_UI_SELECTION_IO_H
#define APP_UI_SELECTION_IO_H

#include "core/selection/seat_choice.h"

namespace app {

// 选座快照现在是 core 值类型（见 core/selection/seat_choice.h）：查询发起时
// 随 AnalysisRequest 冻结，网络线程据此直接组装下单命令。这里保留 app 别名，
// 界面的读写代码与测试不必改动，同一份结构贯穿界面与网络两层。
using SeatChoice = core::SeatChoice;

} // namespace app

#endif // APP_UI_SELECTION_IO_H
