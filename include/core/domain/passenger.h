#ifndef CORE_DOMAIN_PASSENGER_H
#define CORE_DOMAIN_PASSENGER_H

#include <QString>
#include <QMetaType>

namespace core {

struct Passenger
{
    bool operator==(const Passenger &other) const
    {
        // 同一个证件号在 12306 里可能有多条不同票种的乘车人记录（如张三的
        // 成人票与学生票），它们是不同的人选，不能只凭姓名+证件号判等。
        return passName == other.passName && passIdNo == other.passIdNo &&
               passType == other.passType;
    }

    // C++17 不会像 C++20 那样从 operator== 自动生成 operator!=，显式定义并
    // 直接取反，保证两者严格互补、判等逻辑只有一份。
    bool operator!=(const Passenger &other) const { return !(*this == other); }

    QString allEncStr;
    QString passName;
    QString code;
    QString passIdTypeName;
    QString passIdTypeCode;
    QString passIdNo;
    QString passType;
    QString passTypeName;
    QString mobile;
    QString phone;
    QString indexId;
};

}

using PassengerInfo = core::Passenger;

Q_DECLARE_METATYPE(core::Passenger)

#endif // CORE_DOMAIN_PASSENGER_H
