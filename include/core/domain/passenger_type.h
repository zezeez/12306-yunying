#ifndef CORE_DOMAIN_PASSENGER_TYPE_H
#define CORE_DOMAIN_PASSENGER_TYPE_H

#include <QString>

namespace core {

// 票类型（12306 的 passenger_type 字段）：下单时随每个乘车人一起上报。
//
// 过去它是 net/common/endpoints.h 里的 PASSENGERADULT / PASSENGERCHILD …
// 一组字符串宏。协议常量藏在协议头里，业务代码要用就得把整张端点表拖进来
// （连同 URL 与密钥），于是"我要一个成人票码"变成了"我要 include 协议头"。
// 现在它是领域枚举，协议码的映射只在这一处。
//
// 协议码即传输格式，不能重排：1 成人、2 儿童、3 学生、4 残军。
enum class PassengerType {
    Adult = 1,
    Child = 2,
    Student = 3,
    Disabled = 4,
};

// 领域值 → 协议码。
inline QString passengerTypeCode(PassengerType type)
{
    return QString::number(static_cast<int>(type));
}

// 协议码 → 领域值。无法识别的码按成人处理：旧实现里非学生一律走成人这一支，
// 保持同样的兜底语义。
inline PassengerType passengerTypeFromCode(const QString &code)
{
    switch (code.toInt()) {
    case 2:
        return PassengerType::Child;
    case 3:
        return PassengerType::Student;
    case 4:
        return PassengerType::Disabled;
    default:
        return PassengerType::Adult;
    }
}

// 本轮实际上报的票种码：学生模式下原样上报；非学生模式下学生票必须降级为
// 成人票，否则 12306 拒单，其他票种保持原码。提交与候补共用这一处规则，
// 调用方不再各自拼 "3" / "1"。
inline QString effectivePassengerTypeCode(const QString &code, bool studentMode)
{
    if (studentMode || passengerTypeFromCode(code) != PassengerType::Student) {
        return code;
    }
    return passengerTypeCode(PassengerType::Adult);
}

}  // namespace core

#endif // CORE_DOMAIN_PASSENGER_TYPE_H
