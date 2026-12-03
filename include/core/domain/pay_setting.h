#ifndef CORE_DOMAIN_PAY_SETTING_H
#define CORE_DOMAIN_PAY_SETTING_H

// 支付方式与开关。
//
// 枚举值即落盘格式，不能重排：旧的配置里存的就是这些整数下标。

enum PayMethodE {
    EALIPAY,
    EWXPAY,
    EUNIONPAY,
    EGONGSHANGYHPAY,
    ENONGYEYHPAY,
    EZHONGGUOYHPAY,
    EJIANSHEYHPAY,
    EZHAOSHANGYHPAY,
    EYOUCHUYHPAY,
    EJIAOTONGYHPAY,
    EZHONGTIEYTPAY,
    EVISAPAY,
    EPAYMETHODMAX
};

struct PaySetting {
    bool activePay = false;
    enum PayMethodE payMethod = EALIPAY;
};

#endif // CORE_DOMAIN_PAY_SETTING_H
