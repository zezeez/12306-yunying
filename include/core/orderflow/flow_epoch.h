#ifndef CORE_ORDERFLOW_FLOW_EPOCH_H
#define CORE_ORDERFLOW_FLOW_EPOCH_H

#include "core/flow/request_token.h"

namespace core::orderflow {

// 兼容旧名字：订单/候补原来各持一个非原子 FlowEpoch，现在统一复用
// core::flow::RoundToken（原子、begin/invalidate/isCurrent 语义相同）。
// 调用点代码无需改，但全仓只有一套代次实现。
using FlowEpoch = core::flow::RoundToken;

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_EPOCH_H
