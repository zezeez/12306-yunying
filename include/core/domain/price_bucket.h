#ifndef CORE_DOMAIN_PRICE_BUCKET_H
#define CORE_DOMAIN_PRICE_BUCKET_H

namespace core {

// 一份票的"价格档位"：余票文本与票价最终落在哪一档。
//
// 它是领域概念——「二等座的票和无座的票不是一档」是 12306 票价串本身的语义，
// 与界面把表格排成几列无关。过去 core 用表格列号（TrainTableColumnEnum）
// 来表达这件事，等于让数据层知道自己的展示位置；现在 core 只说档位，
// 表格怎么排由 app 层的列布局决定（app/views/traintablecolumn.h）。
//
// 档位与旧表格列一一对应，编号顺序即旧列顺序：
//   SpecialSeat（商务/特等）→ PremiumFirst → First → Second
//   → DeluxeSoftSleeper（高级软卧，动卧票价同档）→ SoftSleeper（一等卧同档）
//   → HardSleeper（二等卧同档）→ SoftSeat → HardSeat → NoSeat → Other
enum class PriceBucket {
    SpecialSeat,
    PremiumFirst,
    First,
    Second,
    DeluxeSoftSleeper,
    SoftSleeper,
    HardSleeper,
    SoftSeat,
    HardSeat,
    NoSeat,
    Other,
};

}  // namespace core

#endif // CORE_DOMAIN_PRICE_BUCKET_H
