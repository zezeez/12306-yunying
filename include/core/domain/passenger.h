#ifndef CORE_DOMAIN_PASSENGER_H
#define CORE_DOMAIN_PASSENGER_H

#include <QDebug>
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

    // 展示串：仅给人看，不参与身份判定。身份判定一律用 operator==。
    // 票种名放进展示串，是为了让同名成人/学生在界面上可区分。
    QString displayName() const { return passName + QLatin1Char('(') + passTypeName + QLatin1Char(')'); }

    // 空键：不指向任何乘车人（姓名与证件号都为空）。列表按键查找时跳过它。
    bool isEmpty() const { return passName.isEmpty() && passIdNo.isEmpty(); }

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

// QTest 的 QCOMPARE 比较失败时要能打印出差异（姓名/证件号/票种）。
// 自由函数（非模板），放在 core 命名空间里由 ADL 找到。
inline QDebug operator<<(QDebug dbg, const Passenger &p)
{
    QDebugStateSaver saver(dbg);
    dbg.nospace();
    dbg << "Passenger(" << p.passName << ", " << p.passIdNo << ", " << p.passType << ")";
    return dbg;
}

} // namespace core

using PassengerInfo = core::Passenger;

Q_DECLARE_METATYPE(core::Passenger)

#endif // CORE_DOMAIN_PASSENGER_H
