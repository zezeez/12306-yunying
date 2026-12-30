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

// 乘车人是否是学生身份（名册原始 passenger_type == "3"）。
inline bool isStudentPassengerType(const QString &code)
{
    return passengerTypeFromCode(code) == PassengerType::Student;
}

// 本轮实际上报的票种码，提交与候补共用这一处规则：
// - 学生票查询（purpose_codes=0X00）时，initDc 回包的 defaultTicketTypes 与
//   limitBuySeatTicketDTO.ticket_type_codes 只有学生票 "3"，因此学生模式下
//   只允许学生身份上报 "3"；非学生身份返回空串，表示不可提交，调用方须跳过。
// - 非学生模式下学生身份降级为成人票 "1"（否则 12306 拒单），其他票种原样。
inline QString effectivePassengerTypeCode(const QString &code, bool studentMode)
{
    if (studentMode) {
        return isStudentPassengerType(code) ? passengerTypeCode(PassengerType::Student)
                                            : QString();
    }
    return isStudentPassengerType(code) ? passengerTypeCode(PassengerType::Adult) : code;
}

// 查询（leftTicket/queryE）与 submitOrderRequest 的 purpose_codes：
// 学生票走 "0X00"（官网 ticket_submit_order.ticket_query_flag.query_student），
// 普通票走 "ADULT"。协议码只在这一处定义，四个网络入口共用。
inline QString queryPurposeCodes(bool studentTicket)
{
    return studentTicket ? QStringLiteral("0X00") : QStringLiteral("ADULT");
}

}  // namespace core

#endif // CORE_DOMAIN_PASSENGER_TYPE_H
