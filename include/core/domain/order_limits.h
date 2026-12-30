#ifndef CORE_DOMAIN_ORDER_LIMITS_H
#define CORE_DOMAIN_ORDER_LIMITS_H

namespace core {

// 官网 initDc.html 的 maxTicketNum / init_limit_ticket_num：
// 单笔订单最多 19 位乘车人，超过须分批下单。
// 唯一事实源，界面提示、分析拦截与提交串生成共用。
constexpr int kMaxPassengersPerOrder = 19;

}  // namespace core

#endif  // CORE_DOMAIN_ORDER_LIMITS_H
