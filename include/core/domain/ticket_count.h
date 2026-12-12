#ifndef CORE_DOMAIN_TICKET_COUNT_H
#define CORE_DOMAIN_TICKET_COUNT_H

namespace core {

// 余票格的值语义。矩阵里仍用 int 承载（便于聚合、比较与跨层传递），
// 但“有/售罄/无数据”这三个特殊值的含义只能在这里定义一次：
//   * kPlenty  —— 12306 的“有”，代表充足；用 10000 作哨兵值，
//                 不表示恰好 10000 张；
//   * kSoldOut —— 12306 的“无”，这一席别已售罄；
//   * kUnknown —— “*” 或越界，没有这一席别的数据。
//
// 直接拿裸数字比较会把“充足”当成一个普通票数参与运算，或在解析失败时把
// “没有数据”当成售罄。所有语义判定都走这个类型，避免两边各写一份约定。
struct TicketCount
{
    static constexpr int kPlenty = 10000;
    static constexpr int kSoldOut = 0;
    static constexpr int kUnknown = -1;

    int value = kUnknown;

    constexpr TicketCount() noexcept = default;
    constexpr explicit TicketCount(int count) noexcept : value(count) {}

    constexpr bool isPlenty() const noexcept { return value == kPlenty; }
    constexpr bool isSoldOut() const noexcept { return value == kSoldOut; }
    constexpr bool isUnknown() const noexcept { return value == kUnknown; }
    // “有”编码成 kPlenty，因此可订就是正数；售罄和无数据都不可订。
    constexpr bool hasTickets() const noexcept { return value > kSoldOut; }

    constexpr bool operator==(const TicketCount &other) const noexcept
    {
        return value == other.value;
    }
    constexpr bool operator!=(const TicketCount &other) const noexcept
    {
        return !(*this == other);
    }
};

} // namespace core

#endif // CORE_DOMAIN_TICKET_COUNT_H
