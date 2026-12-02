#ifndef CORE_ORDERFLOW_FLOW_EPOCH_H
#define CORE_ORDERFLOW_FLOW_EPOCH_H

#include <cstdint>

namespace core::orderflow {

// 订单与候补是两条独立状态机，各自持有一个代次（generation）。
//
// 请求发出时捕获本流程当时的代次，回包回来时比对：代次变了说明这一轮已经结束
// 或重开，迟到回包必须丢弃，否则它会推进新一轮的状态机。
//
// 关键在于两条代次彼此独立：候补入口换代次不能让订单在途回包失效，反之亦然。
// 这正是原先单一 m_flowEpoch 的失效根源——candidateEntry() 也递增同一个代次，
// 一条迟到的查询结果就能把在途订单的轮询回包全部作废。
//
// 推进规则：只有该流程自己的启动命令能推进自己的代次；「取消全部」是独立的
// 显式动作 stopAll()，同时作废两条流程的在途回包。
class FlowEpochs
{
public:
    std::uint64_t order() const { return m_order; }
    std::uint64_t candidate() const { return m_candidate; }

    // 由订单启动命令（submitFromQuery）调用；不影响候补代次。
    std::uint64_t beginOrder() { return ++m_order; }
    // 由候补启动命令（candidateEntry）调用；不影响订单代次。
    std::uint64_t beginCandidate() { return ++m_candidate; }

    // 显式停止全部：两条流程一起换代次，让两边所有在途回包同时失效。
    void stopAll()
    {
        ++m_order;
        ++m_candidate;
    }

    bool isOrderCurrent(std::uint64_t epoch) const { return epoch == m_order; }
    bool isCandidateCurrent(std::uint64_t epoch) const { return epoch == m_candidate; }

private:
    std::uint64_t m_order = 0;
    std::uint64_t m_candidate = 0;
};

} // namespace core::orderflow

#endif // CORE_ORDERFLOW_FLOW_EPOCH_H
