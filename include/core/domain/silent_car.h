#ifndef CORE_DOMAIN_SILENT_CAR_H
#define CORE_DOMAIN_SILENT_CAR_H

#include "core/domain/grab_setting.h"

#include <QString>

namespace core {

// 静音车厢席位偏好 → 官网下单参数 is_jy 的取值映射。
//
// 官网确认订单页（otn/confirmPassenger/initDc）的静音车厢板块 `jy_divnew` 里
// 有两个同 name="quitecar" 的复选框，value 分别是：
//
//   value="J"  请优先为我分配“静音车厢”席位
//   value="F"  请不要为我分配“静音车厢”席位
//
// 页面脚本提交订单时统一走这一行：
//
//   is_jy: $("input[name='quitecar']:checked").val() || "0"
//
// 两个都不勾时 `:checked` 选不到元素，兜底成 "0"（不表态，由系统自行分配）。
// 官网用 onchange 把同组其余复选框取消勾选，所以任意时刻至多一个命中，
// 与本项目的三态单选按钮一一对应。
//
// 放在 core 层而不是 net 层：取值依据是官网页面契约（协议事实），
// 订单流程与候补流程都要用，放 core 才能被两边共享并单测。
inline QString silentCarIsJyValue(SILENTCARMODEE mode)
{
    switch (mode) {
    case ESILENTCARPREFER:
        return QStringLiteral("J");
    case ESILENTCARAVOID:
        return QStringLiteral("F");
    case ESILENTCARNONE:
    default:
        // 越界值一律按"不表态"处理：官网不认识的 is_jy 取值会被服务端拒单，
        // 宁可少一个偏好也不能让整单失败。
        return QStringLiteral("0");
    }
}

} // namespace core

#endif // CORE_DOMAIN_SILENT_CAR_H
