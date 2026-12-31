#ifndef NET_QUERY_PASSENGERSERVICE_H
#define NET_QUERY_PASSENGERSERVICE_H

#include <QList>
#include <QObject>
#include <functional>

#include "core/domain/passenger.h"
#include "core/flow/request_token.h"
#include "net/common/protocolclient.h"
#include "net/contracts/ipassengerservice.h"

class QNetworkReply;
class SessionData;

namespace net {

// 乘车人名册子域的独立实现：只依赖 HttpTransport/SessionData 与组合根注入的
// 两个读取器（选中乘车人快照、下单令牌）。构造线程即所属（网络）线程。
class PassengerService : public IPassengerService, public net::ProtocolClient
{
    Q_OBJECT
public:
    using SelectionProvider = std::function<QList<PassengerInfo>()>;
    using SubmitTokenProvider = std::function<QString()>;

    PassengerService(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                     SessionData &session, SelectionProvider selectionPassengers,
                     QObject *parent = nullptr);

    // 取乘车人时要不要带 REPEAT_SUBMIT_TOKEN：由组合根注入"当前下单令牌"的读取器。
    void setSubmitTokenProvider(SubmitTokenProvider provider)
    {
        m_submitTokenProvider = std::move(provider);
    }

    void getPassengerInfo() override;

private:
    bool requireNetworkThread(const char *entry) const;
    void getPassengerInfoReply(QNetworkReply *reply, quint64 epoch);

    SessionData &m_session;
    // 结构化乘车人快照，用于把服务端名册按 Passenger::operator== 分组。
    SelectionProvider m_selectionPassengers;
    // 当前下单令牌的读取器（由订单流提供），未接线时取乘车人不带该字段。
    SubmitTokenProvider m_submitTokenProvider;
};

} // namespace net

#endif // NET_QUERY_PASSENGERSERVICE_H
