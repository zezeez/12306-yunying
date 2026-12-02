#ifndef CORE_ORDERFLOW_FLOW_EPOCH_H
#define CORE_ORDERFLOW_FLOW_EPOCH_H

#include <cstdint>

namespace core::orderflow {

// 单条流程的代次（generation）。每条流程各持一个实例，订单与候补不再共用
// 同一个代次对象——也就不再需要 order()/candidate() 两个访问器和
// isOrderCurrent()/isCandidateCurrent() 两套布尔在调用点分流。
//
// 请求发出时捕获当时的值，回包回来时比对：代次变了说明这一轮已经结束或重开，
// 迟到回包必须丢弃，否则它会推进新一轮的状态机。
//
// 推进规则：只有该流程自己的启动命令能推进自己的代次；「取消全部」是显式的
// stopAll()，由 OrderFlowImpl 依次作废两个策略对象里的代次。
class FlowEpoch
{
public:
    std::uint64_t value() const { return m_value; }
    // 新一轮开始：作废本流程所有在途回包。
    std::uint64_t begin() { return ++m_value; }
    // 停止本流程：同样作废在途回包，但不改变「是否开过轮」的语义。
    void invalidate() { ++m_value; }
    bool isCurrent(std::uint64_t epoch) const { return epoch == m_value; }

private:
    std::uint64_t m_value = 0;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_EPOCH_H
