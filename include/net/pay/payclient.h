#ifndef NET_PAYCLIENT_H
#define NET_PAYCLIENT_H

#include "core/flow/request_token.h"
#include "net/contracts/ipayservice.h"
#include "net/common/protocolclient.h"
#include "net/transport/http_request.h"
#include "net/transport/request_handle.h"

#include <QObject>
#include <QString>

#include <functional>

class QNetworkReply;

namespace net { class StunClient; class TempFileRegistry; }

// 支付域：未完成订单查询与续付、支付页初始化、网页收银台，以及候补（cxxx）
// 对应的排队与支付检查。纯协议层，不碰 UI。
//
// 这里只做两件事：把回包解析成事实（并写进 PayContext），以及给状态机已有的
// 边挂「发下一步请求」的动作。下一步去哪、什么时候算终态，全部由 PayFlow 决定。
class PayClient : public IPayService, public net::ProtocolClient
{
    Q_OBJECT
public:
    PayClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
              net::TempFileRegistry &tempFiles, net::StunClient &stun);

    // IPayService
    void queryNoCompleteOrder() override;
    void cqueryQueue() override;
    void cancelManualPayQuery() override;
    void warmPublicIp() override;
    void payAfterOrderSucceeded() override;
    void payAfterCandidateSucceeded() override;
    void setSubmitToken(const QString &token) override;
    core::payflow::PayFlowState payState() const override;

    // PAY-M5：会话失效通知钩子。由 NetworkStack 注入指向 LoginClient::reportSessionLost，
    // 使支付域识别到 isRelogin/登录 HTML 后能触发登录域统一收尾（同网络线程同步调用）。
    void setSessionLostNotifier(std::function<void()> notifier)
    {
        m_sessionLostNotifier = std::move(notifier);
    }

private:
    using PayFlowState = core::payflow::PayFlowState;
    using PayFlowEvent = core::payflow::PayFlowEvent;
    using PayFlowAction = core::payflow::PayFlow::Action;

    // 网络线程入口护栏（M1）：命令入口必须经 post() 投递；
    // debug 断言，release 告警并拒绝执行。payState() 是可读观察器，不走护栏。
    bool requireNetworkThread(const char *entry) const;

    // 状态推进的唯一出口：解析函数只给事件，DispatchResult 在这里统一收口。
    void advance(PayFlowEvent event);
    void fail(core::FailureCategory category, const QString &detail);
    // PAY-M2：查询类回包的业务失败分流（status=false / messages / isRelogin）。
    // 返回 true 表示已识别为业务失败并 fail()，调用方须立即 return。
    bool rejectQueryBusinessFailure(const QVariantMap &varMap,
                                    const core::ReplyResult &replyCheck,
                                    const QString &fallbackDetail);
    void attach(PayFlowState from, PayFlowEvent event, PayFlowState to, const PayFlowAction& action);

    // 状态机边上的动作：只发本步请求，不直接调用下一步。
    void requestPublicIp();
    void requestPayCheckNew();
    void requestPayOrderInit();
    void requestPayNoCompleteOrder();
    bool requestPayWebBusiness();
    void requestCqueryQueue();
    void requestCpayNoCompleteOrder();
    void requestCpayOrderInit();
    void requestCpayCheck();
    void requestNoCompleteOrder();

    // 回包 → 事实 → 事件
    // R2-P2-10：携带发起时冻结的代次，旧轮遗留的 STUN 回包不得锁存本轮 ipCompleted。
    void onPublicIpReady(const QString &ip, quint64 serial);
    void queryNoCompleteOrderReply(QNetworkReply *reply);
    void payNoCompleteOrderReply(QNetworkReply *reply);
    void payOrderInitReply(QNetworkReply *reply);
    void payCheckNewReply(QNetworkReply *reply);
    void payWebBusinessReply(QNetworkReply *reply);
    void cqueryQueueReply(QNetworkReply *reply);
    void cpayNoCompleteOrderReply(QNetworkReply *reply);
    void cpayOrderInitReply(QNetworkReply *reply);
    void cpayCheckReply(QNetworkReply *reply);

    // 支付页缓存文件的写入结果也要变成事件，不能只写日志后让状态机停在原地。
    void publishPaymentPage(const QByteArray &html);

    // PAY-M3：支付机忙时被拒的自动唤起意图挂起到下一轮，Idle/终态后补发。
    void flushPendingAutoPay();

    net::TempFileRegistry &m_tempFiles;
    net::StunClient &m_stun;
    core::payflow::PayFlow m_flow;
    core::payflow::PayContext m_context;
    // 本轮下单的服务端令牌副本。只在支付域内使用，不再读 SessionData 大对象。
    QString m_submitToken;
    // 登录成功后预热的公网 IP：它不属于某一轮支付，进程内可跨轮复用。
    QString m_warmPublicIp;
    // 预热 IP 的取到时刻（QDateTime::currentMSecsSinceEpoch()）。
    // 0 表示还没有可用缓存；与 kPublicIpCacheTtlMs 一起决定支付时是否重取。
    qint64 m_warmPublicIpAtMs = 0;
    // R2-P2-10：每次 requestPublicIp() 递增，回包按冻结的 serial 校验，
    // 作废上一轮遗留的 STUN 回调，避免其锁存本轮 ipCompleted 绕过 IP 等待。
    core::flow::RoundToken m_ip;
    bool isStaleIpRound(quint64 serial) const { return m_ip.isStale(serial); }
    // 单飞：登录预热与支付发起可能在同一次 STUN 查询上重叠。fetch() 会 abort
    // 在途请求，因此并发调用共用同一次查询：第二个调用只推进代次，不重发 fetch，
    // 回调按当前代次收敛，既不打断预热也让本轮拿到结果。
    core::flow::SingleFlight m_ipFlight;
    // 最近一次 STUN 失败的时刻（毫秒）；负缓存窗口内不再白等一整轮预算。
    qint64 m_ipLastFailAtMs = 0;
    // PAY-M5：会话失效通知钩子（见 setSessionLostNotifier）。
    std::function<void()> m_sessionLostNotifier;
    // PAY-M3：忙时被拒的自动唤起意图（0=无，1=订单成功，2=候补成功）。
    int m_pendingAutoPay = 0;
    // T7：支付查询轮次与活动请求句柄。超时取消时作废旧代次并 abort 活动 hop，
    // 迟到回包按代次丢弃，状态机复位以接受重试。
    core::flow::RoundToken m_manualPayRound;
    net::http::RequestHandlePtr m_activePayHandle;
    void sendPayRequest(net::http::HttpRequest request,
                        std::function<void(QNetworkReply *)> handler);
};

#endif // NET_PAYCLIENT_H
