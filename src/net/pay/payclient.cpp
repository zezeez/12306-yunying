#include "net/pay/payclient.h"
#include "core/config/data_paths.h"
#include "core/domain/literals.h"
#include "core/payflow/payflow.h"
#include "lib/base64/include/base64.h"
#include "net/common/endpoints.h"
#include "net/orderflow/flowcontroller.h"
#include "net/net_meta_types.h"
#include "net/stun/stunclient.h"
#include "net/transport/httptransport.h"
#include "net/transport/tempfileregistry.h"
#include "core/protocol/request_params.h"

#include <QDateTime>
#include <QDomDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>

using net::http::HttpRequest;

using namespace core::payflow;

namespace {

// 支付页 HTML 通过 file:// 交给本地浏览器展示，用户可能在页面停留较久。
// 旧值 1000ms 之所以"恰好没生效"（登记表从不读超时），是因为真按 1s 回收
// 会在用户仍看支付页时删掉文件。这里给足 30 分钟：单页使用时限有界，
// 长会话不再单调增长，又不会误删仍在展示的页面。
constexpr int kTempFileLifetimeMs = 30 * 60 * 1000;

// STUN 失败后的负缓存窗口：国内网络下失败往往连续发生，短时间内重复发起
// 只会让每笔支付都白等 3-4 秒预算。窗口内直接用旧值（若有）收敛 IP 阶段。
constexpr qint64 kIpNegativeCacheMs = 15 * 1000;

// checkNew 空 payForm 的有界重试：快速提交省掉 checkUser/getQueueCount 后，
// 出票成功到主动唤起支付之间订单落定偶有延迟，给服务端留出短暂窗口。
// 只重查只读的 checkNew，不重发有副作用的确认/网关步骤。
constexpr int kPayFormEmptyMaxRetries = 2;
constexpr int kPayFormEmptyRetryDelayMs = 600;

// 与订单流程 plainServerMessage 同语义：12306 的 messages 偶尔带 HTML 标签，
// 这里只做「取第一条 + 去标签」，不做任何文案判定——分类统一交给
// FlowController::classifyBusinessReply()，避免「系统忙」等词散落多处。
QString businessFailureMessage(const QVariantMap &varMap)
{
    const QStringList messages = varMap.value(_("messages")).toStringList();
    if (messages.isEmpty()) {
        return QString();
    }
    static const QRegularExpression htmlTag(QStringLiteral("<[^>]*>"));
    QString text = messages.first();
    text.remove(htmlTag);
    return text;
}

// /payOrder/init 等端点正常回包是 HTML，但会话失效时 12306 会回
// 登录页（含 /otn/login/init）。门禁要求这些端点只做传输层检查，不能按 JSON
// 解析；这里在传输检查通过后扫描正文特征，把登录页识别成会话失效。
bool looksLikeLoginPage(const QByteArray &body)
{
    return body.contains("/otn/login/init") || body.contains("login/init");
}

QStringList bankIds()
{
    // 对应 PayMethodE，顺序即配置里的下标，不能重排。
    return QStringList{
        _("33000010"), // 支付宝
        _("33000020"), // 微信支付
        _("00011000"), // 中国银联
        _("01020000"), // 工商银行
        _("01030000"), // 农业银行
        _("01040000"), // 中国银行
        _("01050000"), // 建设银行
        _("03080000"), // 招商银行
        _("01009999"), // 邮储银行
        _("03010000"), // 交通银行
        _("00011001"), // 中铁银通卡
        _("00000000")  // VISA 国际卡
    };
}

} // namespace

PayClient::PayClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                     net::TempFileRegistry &tempFiles, net::StunClient &stun)
    : IPayService()
    , net::ProtocolClient(http, metrics, log)
    , m_tempFiles(tempFiles)
    , m_stun(stun)
{
    // 支付状态要跨线程送到界面线程，元类型统一在 net::registerNetMetaTypes() 注册。
    net::registerNetMetaTypes();

    // 失败事实只有一个出口：终态钩子收口 Referer、日志与用户可见结局，
    // 回包函数不再各自清理。
    m_flow.setTerminalHandler([this](PayFlowState state, core::FailureCategory category) {
        if (category != core::FailureCategory::None && !m_context.failureDetail.isEmpty()) {
            logMessage(m_context.failureDetail, core::LogBus::LevelError);
        }
        this->http().resetRefererUrl();
        // 支付终态必须用户可见：只写日志（LogDock 默认隐藏）会让失败完全
        // 静默。统一在这里 emit 结局事实，GUI 负责呈现。
        emit paymentFinished(state,
                             QString::fromLatin1(core::failureCategoryName(category)),
                             m_context.failureDetail);
    });

    const auto clearRound = [this](PayContext &context) {
        context.clear();
        // 登录成功的预热 IP 跨轮复用；它不属于任何一轮支付，不能跟着轮次清掉。
        context.publicIp = m_warmPublicIp;
        return true;
    };
    // 手动菜单（查询未完成订单/待支付候补单）不再被 activePay 开关拦截。
    // 用户主动点「支付未支付订单」即明确的支付意图；开关只约束「自动唤起」
    // 路径（订单/候补成功后由控制器判 activePay 再走 Begin*Direct）。移走守卫
    // 后，全新安装（activePay=false）也能通过手动菜单完成支付。
    const auto startOrderDirect = [this, clearRound](PayContext &context) {
        return clearRound(context) && (requestPublicIp(), requestPayCheckNew(), true);
    };
    const auto startCandidateDirect = [this, clearRound](PayContext &context) {
        return clearRound(context) && (requestPublicIp(), requestCpayOrderInit(), true);
    };

    // 四个入口都从 Idle 或终态起一轮：入口动作发第一步请求，旧轮次的暂存清掉。
    for (PayFlowState from : {PayIdle, PaySucceeded, PayFailed, PayCancelled}) {
        attach(from, PayFlowEvent::BeginOrder, PayQueryingOrder,
               [this, clearRound](PayContext &context) {
                   return clearRound(context) && (requestNoCompleteOrder(), true);
               });
        attach(from, PayFlowEvent::BeginCandidate, PayQueryingCandidate,
               [this, clearRound](PayContext &context) {
                   return clearRound(context) && (requestCqueryQueue(), true);
               });
        attach(from, PayFlowEvent::BeginOrderDirect, PayCheckingOrder, startOrderDirect);
        attach(from, PayFlowEvent::BeginCandidateDirect, PayInitializingCandidate,
               startCandidateDirect);
    }

    // 动作只负责发本步请求。返回 false 时状态机自己走失败边并跑终态钩子。
    attach(PayQueryingOrder, PayFlowEvent::Succeeded, PayStartingOrder,
           [this](PayContext &) {
               // 手动菜单查到订单后直接发支付请求，不再受自动唤起开关约束。
               requestPayNoCompleteOrder();
               return true;
           });
    attach(PayStartingOrder, PayFlowEvent::Succeeded, PayInitializingOrder,
           [this](PayContext &) {
               requestPayOrderInit();
               return true;
           });
    attach(PayInitializingOrder, PayFlowEvent::Succeeded, PayCheckingOrder,
           [this](PayContext &) {
               requestPublicIp();
               requestPayCheckNew();
               return true;
           });
    // 只读的 payCheckNew 空表单重试：延迟重查并严格校验代次与状态，
    // 取消/新轮次后迟到定时器不得把旧请求发到新一轮。
    attach(PayCheckingOrder, PayFlowEvent::RetryCheckNew, PayCheckingOrder,
           [this](PayContext &) {
               const quint64 serial = m_manualPayRound.value();
               QTimer::singleShot(kPayFormEmptyRetryDelayMs, this, [this, serial]() {
                   if (m_manualPayRound.isStale(serial) ||
                       m_flow.state() != PayCheckingOrder) {
                       return;
                   }
                   logMessage(_("支付表单尚未就绪，稍后重试主动唤起支付..."));
                   requestPayCheckNew();
               });
               return true;
           });
    attach(PayWaitingIp, PayFlowEvent::IpReady, PayOpeningPage,
           [this](PayContext &) { return requestPayWebBusiness(); });
    attach(PayOpeningPage, PayFlowEvent::Succeeded, PaySucceeded,
           [this](PayContext &context) {
               emit paymentPageReady(context.pageUrl);
               return true;
           });

    attach(PayQueryingCandidate, PayFlowEvent::Succeeded, PayStartingCandidate,
           [this](PayContext &) {
               // 同普通订单，候补手动菜单不再受 activePay 守卫拦截。
               requestCpayNoCompleteOrder();
               return true;
           });
    attach(PayStartingCandidate, PayFlowEvent::Succeeded, PayInitializingCandidate,
           [this](PayContext &) {
               requestPublicIp();
               requestCpayOrderInit();
               return true;
           });
    attach(PayInitializingCandidate, PayFlowEvent::Succeeded, PayCheckingCandidate,
           [this](PayContext &) {
               requestCpayCheck();
               return true;
           });
}

void PayClient::attach(PayFlowState from, PayFlowEvent event, PayFlowState to, const PayFlowAction& action)
{
    if (!m_flow.setAction(from, event, to, action)) {
        logMessage(_("支付状态机动作注册失败，已拒绝挂接"));
    }
}

void PayClient::advance(PayFlowEvent event)
{
    const core::orderflow::DispatchResult result = m_flow.dispatch(event, m_context);
    using core::orderflow::DispatchResult;
    if (result == DispatchResult::ActionFailedTerminated ||
        result == DispatchResult::ActionFailedNoTerminalEdge) {
        logMessage(_("支付步骤失败，本轮支付已停止"));
    }
    if (result == DispatchResult::Rejected && event != PayFlowEvent::IpReady) {
        // 重复点击菜单或上一轮还在跑时，状态机拒绝新事件；不能静默丢掉。
        logMessage(_("当前支付状态不接受该步骤，已忽略"));
    }
    if (result != DispatchResult::Rejected) {
        emit paymentStateChanged(m_flow.state());
    }
    // 本轮落到空闲/终态后，补发此前被拒的自动唤起意图。用 queued
    // 投递避免在 dispatch/终态钩子的调用栈内递归进入下一轮状态机。
    if (m_pendingAutoPay != 0 && !m_flow.isActive()) {
        QMetaObject::invokeMethod(this, &PayClient::flushPendingAutoPay,
                                  Qt::QueuedConnection);
    }
}

void PayClient::fail(core::FailureCategory category, const QString &detail)
{
    m_context.failureCategory = category;
    m_context.failureDetail = detail;
    advance(PayFlowEvent::Failed);
}

bool PayClient::rejectQueryBusinessFailure(const QVariantMap &varMap,
                                           const core::ReplyResult &replyCheck,
                                           const QString &fallbackDetail)
{
    // 查询类回包先看业务状态再判「有没有订单」。若忽略顶层 status=false、
    // messages、data.isRelogin，登录失效/系统忙会被折成「没有待支付订单」，
    // 用户误以为无单、真实订单却超时取消。
    const QVariantMap data = varMap.value(_("data")).toMap();
    const QString message = businessFailureMessage(varMap);
    const bool statusFalse = varMap.contains(_("status")) && !varMap.value(_("status")).toBool();
    const bool relogin = data.value(_("isRelogin")).toBool();
    if (!statusFalse && message.isEmpty() && !relogin) {
        return false;
    }
    const QString detail = message.isEmpty() ? fallbackDetail : message;
    core::ReplyResult classified;
    if (relogin) {
        // businessReply 是 FlowController 的 protected 方法，PayClient 不是它的子类。
        // 会话失效类别是确定的，直接构造事实即可，无需借业务分类器的文案匹配。
        classified = replyCheck;
        classified.kind = core::ReplyKind::BusinessError;
        classified.category = core::FailureCategory::SessionExpired;
        classified.detail = detail;
    } else {
        classified = FlowController::classifyBusinessReply(replyCheck, detail);
    }
    // 会话失效时通知登录域统一收尾（清空匿名快照、重探、引导重登）。
    if (classified.category == core::FailureCategory::SessionExpired && m_sessionLostNotifier) {
        m_sessionLostNotifier();
    }
    fail(classified.category, detail);
    return true;
}

core::payflow::PayFlowState PayClient::payState() const
{
    return m_flow.state();
}

bool PayClient::requireNetworkThread(const char *entry) const
{
    // 统一委托 ProtocolClient 基类守卫，消除重复的断言/日志口径。
    return ProtocolClient::requireNetworkThread(this, entry, "PayClient");
}

void PayClient::setSubmitToken(const QString &token)
{
    if (!requireNetworkThread("setSubmitToken")) {
        return;
    }
    m_submitToken = token;
}

void PayClient::queryNoCompleteOrder()
{
    if (!requireNetworkThread("queryNoCompleteOrder")) {
        return;
    }
    // 手动续付没有本轮新下单，清掉上次遗留的提交令牌，
    // 避免把陈旧 REPEAT_SUBMIT_TOKEN 发给网关。自动直付路径由订单成功时
    // setSubmitToken 注入新令牌，不走这里，不受影响。
    m_submitToken.clear();
    advance(PayFlowEvent::BeginOrder);
}

void PayClient::cqueryQueue()
{
    if (!requireNetworkThread("cqueryQueue")) {
        return;
    }
    m_submitToken.clear();
    advance(PayFlowEvent::BeginCandidate);
}

void PayClient::cancelManualPayQuery()
{
    if (!requireNetworkThread("cancelManualPayQuery")) {
        return;
    }
    // 作废本轮所有在途回包并中止活动 hop，状态机回 Idle 接受重试。
    m_manualPayRound.invalidate();
    if (m_activePayHandle) {
        m_activePayHandle->abortActive();
        m_activePayHandle.reset();
    }
    m_flow.reset();
    m_context.clear();
    m_pendingAutoPay = 0;
}

void PayClient::sendPayRequest(net::http::HttpRequest request,
                               const std::function<void(QNetworkReply *)> &handler)
{
    const quint64 serial = m_manualPayRound.value();
    if (!request.handle) {
        request.handle = std::make_shared<net::http::RequestHandle>();
    }
    m_activePayHandle = request.handle;
    http().send(request, [this, serial, handler](QNetworkReply *reply_) {
        if (m_manualPayRound.isStale(serial)) {
            return;
        }
        handler(reply_);
    });
}

void PayClient::warmPublicIp()
{
    if (!requireNetworkThread("warmPublicIp")) {
        return;
    }
    requestPublicIp();
}

void PayClient::payAfterOrderSucceeded()
{
    if (!requireNetworkThread("payAfterOrderSucceeded")) {
        return;
    }
    // 支付机忙时若直接 advance，BeginOrderDirect 会被状态机 Rejected
    // 并静默丢弃，用户出票成功却永远等不到支付页。挂起意图，待本轮 Idle/终态后补发。
    if (m_flow.isActive()) {
        m_pendingAutoPay = 1;
        logMessage(_("当前正在处理另一笔支付，订单支付将在其完成后自动继续"));
        return;
    }
    advance(PayFlowEvent::BeginOrderDirect);
}

void PayClient::payAfterCandidateSucceeded()
{
    if (!requireNetworkThread("payAfterCandidateSucceeded")) {
        return;
    }
    if (m_flow.isActive()) {
        m_pendingAutoPay = 2;
        logMessage(_("当前正在处理另一笔支付，候补订单支付将在其完成后自动继续"));
        return;
    }
    advance(PayFlowEvent::BeginCandidateDirect);
}

void PayClient::flushPendingAutoPay()
{
    if (m_pendingAutoPay == 0) {
        return;
    }
    // 只在回到空闲/终态时补发；补发前先清标志，避免递归重入再次触发。
    if (m_flow.isActive()) {
        return;
    }
    const int pending = m_pendingAutoPay;
    m_pendingAutoPay = 0;
    if (pending == 1) {
        advance(PayFlowEvent::BeginOrderDirect);
    } else if (pending == 2) {
        advance(PayFlowEvent::BeginCandidateDirect);
    }
}

void PayClient::requestPublicIp()
{
    // 每次请求推进一个代次。缓存/负缓存短路分支也会递增，使上一轮
    // 在途 STUN 回调立即作废——否则它会锁存本轮 ipCompleted 绕过 IP 等待。
    // 单飞回调在触发时读 m_ip.value()，天然归属最新一轮，无需在此冻结 serial。
    m_ip.begin();
    // 缓存短路：登录成功 prewarm 取到的公网 IP 在有效期内直接复用，
    // 同一 IP 不再为每笔支付重跑一次 STUN。判定是纯函数，时间由本处取。
    // 命中时只填本轮上下文的 IP 事实并置 IP 阶段锁存；绝不在状态机动作里
    // 同步 advance(IpReady)——payForm 可能还没到，且会造成 dispatch 重入。
    // 后续 payCheckNewReply/cpayCheckReply 的 (ipCompleted || hasPublicIp())
    // 补发逻辑负责把流程推进到 PayOpeningPage。
    if (publicIpCacheFresh(m_warmPublicIp, m_warmPublicIpAtMs,
                           QDateTime::currentMSecsSinceEpoch())) {
        logMessage(_("复用缓存的公网IP，跳过公网IP查询"));
        m_context.publicIp = m_warmPublicIp;
        m_context.ipCompleted = true;
        return;
    }

    // 负缓存/旧值兜底：短时间内刚失败过，就不再让每笔支付白等一整轮预算。
    // 有上次成功值时沿用它收敛 IP 阶段（支付页只是记录 merCustomIp）；
    // 没有旧值则不能伪造 IP，落到下面真实查一次。
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!m_warmPublicIp.isEmpty() && m_ipLastFailAtMs > 0
        && nowMs - m_ipLastFailAtMs < kIpNegativeCacheMs) {
        logMessage(_("公网 IP 近期查询失败，沿用上次成功值继续收银台"));
        m_context.publicIp = m_warmPublicIp;
        m_context.ipCompleted = true;
        return;
    }

    // 单飞：登录预热与支付发起可能重叠。StunClient::fetch() 会 abort 在途请求，
    // 并发再发一次会打断预热并重新等满预算。已有在途查询时共用它：本轮代次
    // 已由 begin() 推进，回调在触发时读当前代次收敛，自然归属最新一轮。
    if (!m_ipFlight.tryClaim()) {
        return;
    }

    // 改用 STUN Binding 请求取公网映射地址，替代 ifconfig.me HTTP 查询：
    // STUN 是标准协议、响应带事务 ID 校验，且不需要第三方 HTTP 服务。
    // 回调在 STUN 组件所在线程（网络线程）触发，与状态机同线程。
    m_stun.fetch([this](const QString &ip) { onPublicIpReady(ip, m_ip.value()); });
}

void PayClient::onPublicIpReady(const QString &ip, quint64 serial)
{
    // 单飞名额随本次查询收敛而释放：后续请求可以重新发起 STUN。
    m_ipFlight.release();
    // 丢弃上一轮遗留的 STUN 回包。它携带旧 serial，若锁存本轮
    // ipCompleted 会让本轮带着空/旧 IP 直冲收银台，绕过本轮 IP 等待。
    if (isStaleIpRound(serial)) {
        return;
    }
    // 无论取到与否，IP 阶段都算结束。STUN 组件有总预算超时，回调
    // 一定到达；早到/迟到都用这一锁存事实收敛，杜绝 PayWaitingIp 卡死。
    m_context.ipCompleted = true;
    if (ip.isEmpty()) {
        // 记下失败时刻供负缓存窗口使用：窗口内不再为同一失败白等预算。
        m_ipLastFailAtMs = QDateTime::currentMSecsSinceEpoch();
        logMessage(core::logLine() << "get public ip failed:" << _("STUN 未返回公网地址"));
    } else {
        m_warmPublicIp = ip;
        m_warmPublicIpAtMs = QDateTime::currentMSecsSinceEpoch();
        m_ipLastFailAtMs = 0;
        m_context.publicIp = ip;
    }
    // IP 取不到也继续走收银台：为空时用户还能去官网/APP 完成支付。
    if (m_flow.isActive()) {
        advance(PayFlowEvent::IpReady);
    }
}

void PayClient::requestNoCompleteOrder()
{
    QUrl url(_(QUERYNOCOMPLETEORDER));
    ReqParam param;
    param.put(_("_json_att"), QLatin1String(""));

    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { queryNoCompleteOrderReply(reply_); });
    logMessage(_("正在查询待支付订单..."));
}

void PayClient::queryNoCompleteOrderReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("查询待支付订单失败"));
        return;
    }

    // 先分流业务错误/会话失效，再判有没有订单。
    if (rejectQueryBusinessFailure(varMap, replyCheck, _("查询待支付订单失败"))) {
        return;
    }
    const QVariantList dbList = varMap.value(_("data")).toMap().value(_("orderDBList")).toList();
    const PayReplyVerdict verdict = judgeNoCompleteOrderReply(true, !dbList.isEmpty());
    if (verdict == PayReplyVerdict::NoPending) {
        logMessage(_("当前没有待支付的订单"));
        advance(PayFlowEvent::NoPendingOrder);
        // NoPending 回 PayIdle 不进终态钩子，单独补结局事实。
        emit paymentFinished(m_flow.state(), QString(), _("当前没有待支付的订单"));
        return;
    }

    const QVariantMap itemMap = dbList.first().toMap();
    m_context.sequenceNo = itemMap[_("sequence_no")].toString();
    QString arriveTime;
    const QVariantList tickets = itemMap[_("tickets")].toList();
    for (const QVariant &ticket : tickets) {
        const QVariantMap stationTrain = ticket.toMap().value(_("stationTrainDTO")).toMap();
        arriveTime += stationTrain[_("station_train_code")].toString() + ',' +
                      stationTrain[_("arrive_time")].toString() + ';';
    }
    m_context.arriveTime = arriveTime;
    advance(PayFlowEvent::Succeeded);
}

void PayClient::requestPayNoCompleteOrder()
{
    QUrl url(_(PAYNOCOMPLETEORDER));
    ReqParam param;
    param.put(_("sequence_no"), m_context.sequenceNo);
    param.put(_("pay_flag"), _("pay"));
    param.put(_("arrive_time_str"), core::Encoded(m_context.arriveTime.toUtf8().toPercentEncoding()));

    logMessage(_("正在支付订单号为%1的订单...").arg(m_context.sequenceNo));
    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { payNoCompleteOrderReply(reply_); });
}

void PayClient::payNoCompleteOrderReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("支付请求失败"));
        return;
    }

    const bool status = varMap[_("status")].toBool();
    const QVariantMap data = varMap[_("data")].toMap();
    const QString existError = data[_("existError")].toString();
    const PayReplyVerdict verdict =
        judgePayNoCompleteOrderReply(true, status, existError == _("Y"));
    if (verdict != PayReplyVerdict::Proceed) {
        const QString detail = existError == _("Y")
                                   ? _("尝试支付时遇到错误：") + data[_("errorMsg")].toString()
                                   : _("支付请求未成功, 支付中止");
        logMessage(detail);
        fail(core::FailureCategory::BusinessRejected, detail);
        return;
    }
    advance(PayFlowEvent::Succeeded);
}

void PayClient::requestPayOrderInit()
{
    QUrl url(_(PAYORDERINIT));
    ReqParam param;
    param.put(_("_json_att"), QLatin1String(""));
    param.put(_("REPEAT_SUBMIT_TOKEN"), m_submitToken);

    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { payOrderInitReply(reply_); });
}

void PayClient::payOrderInitReply(QNetworkReply *reply)
{
    // /payOrder/init 只负责初始化 session，正常回包可能是 HTML 初始化页，不是
    // JSON；master 即使解析失败也继续下一步，响应内容从不参与成败判定。
    // 这里只做传输层检查：放行 HTML，但真实网络/HTTP 失败仍停止支付。
    // 走 replyIsOk()/parseJson() 会把合法 text/html 误报成「非 JSON 响应」，
    // 误计 EBADREPLY，还会误停整个支付流程。
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("支付初始化失败，已停止本次支付流程。"));
        return;
    }
    // 会话失效时这里回的是登录页 HTML，不能当初始化成功放行到下一步。
    if (looksLikeLoginPage(reply->readAll())) {
        if (m_sessionLostNotifier) {
            m_sessionLostNotifier();
        }
        fail(core::FailureCategory::SessionExpired, _("登录态已失效，请重新登录后再支付"));
        return;
    }
    advance(PayFlowEvent::Succeeded);
}

void PayClient::requestPayCheckNew()
{
    QUrl url(_(PAYCHECKNEW));
    ReqParam param;
    param.put(_("batch_nos"), QLatin1String(""));
    param.put(_("coach_nos"), QLatin1String(""));
    param.put(_("seat_nos"), QLatin1String(""));
    param.put(_("passenger_id_types"), QLatin1String(""));
    param.put(_("passenger_id_nos"), QLatin1String(""));
    param.put(_("passenger_names"), QLatin1String(""));
    param.put(_("allEncStr"), QLatin1String(""));
    param.put(_("insure_price_all"), QLatin1String(""));
    param.put(_("insure_types"), QLatin1String(""));
    param.put(_("if_buy_insure_only"), _("N"));
    param.put(_("ins_selected_time"), QLatin1String(""));
    param.put(_("ins_clause_time"), QLatin1String(""));
    param.put(_("ins_notice_time"), QLatin1String(""));
    param.put(_("hasBoughtIns"), QLatin1String(""));
    param.put(_("ins_id"), QLatin1String(""));
    param.put(_("_json_att"), QLatin1String(""));

    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { payCheckNewReply(reply_); });
    logMessage(_("正在主动唤起支付..."));
}

void PayClient::payCheckNewReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("主动唤起支付失败"));
        return;
    }
    // 业务拒绝、会话失效、空 payForm 统一在此识别，不能靠下一状态
    // requestPayWebBusiness 才报「缺少 tranData」——那会把登录失效/系统忙错分类。
    if (rejectQueryBusinessFailure(varMap, replyCheck, _("主动唤起支付失败"))) {
        return;
    }
    const QVariantMap data = varMap.value(_("data")).toMap();
    const QVariantMap payForm = data.value(_("payForm")).toMap();
    // payForm/tranData 缺失：先在只读 checkNew 上做有界延迟重查（订单落定偶有延迟），
    // 重试耗尽仍为空才按协议失败，不 fail-open 到下一步。
    if (payForm.value(_("tranData")).toString().isEmpty()) {
        if (m_context.payFormEmptyRetries < kPayFormEmptyMaxRetries) {
            ++m_context.payFormEmptyRetries;
            logMessage(_("支付表单尚未就绪（%1/%2），稍后重查")
                           .arg(m_context.payFormEmptyRetries)
                           .arg(kPayFormEmptyMaxRetries));
            advance(PayFlowEvent::RetryCheckNew);
            return;
        }
        // 脱敏诊断：只记顶层 status 与 payForm 是否存在，不打印令牌/表单正文。
        logMessage(QStringLiteral("payCheckNew 无 payForm/tranData：status=%1, hasPayForm=%2")
                       .arg(varMap.value(_("status")).toString(),
                            data.contains(_("payForm")) ? QStringLiteral("true")
                                                        : QStringLiteral("false")),
                   core::LogBus::LevelError);
        fail(core::FailureCategory::Protocol, _("支付表单数据缺失，支付中止"));
        return;
    }
    m_context.payFormEmptyRetries = 0;
    m_context.payForm = payForm;
    advance(PayFlowEvent::Succeeded);
    // IP 与 payForm 谁先到都行。补发条件用 ipCompleted（成功/失败
    // 都置位）而非 hasPublicIp()：IP 失败回包先到时曾命中其他状态的自环被吞掉，
    // 若这里还看 publicIp 就再没人补发，PayWaitingIp 永久卡死。预热 IP 成功时
    // hasPublicIp() 仍为真，一并放行。
    if (m_context.ipCompleted || m_context.hasPublicIp()) {
        advance(PayFlowEvent::IpReady);
    }
}

bool PayClient::requestPayWebBusiness()
{
    QUrl url(_(PAYWEBBUSINESS));
    ReqParam param;
    const QString tranData = m_context.payForm[_("tranData")].toString();
    if (tranData.isEmpty()) {
        m_context.failureCategory = core::FailureCategory::Protocol;
        m_context.failureDetail = _("支付表单缺少 tranData，支付中止");
        logMessage(m_context.failureDetail);
        return false;
    }

    QByteArray encoded = tranData.toUtf8();
    encoded.replace("\r\n", QByteArray());
    size_t len = 0;
    uint8_t *data = decode_base64(encoded.constData(), encoded.size(), &len);
    if (data == nullptr || len == 0) {
        delete [] data;
        m_context.failureCategory = core::FailureCategory::Protocol;
        m_context.failureDetail = _("无法解码支付表单，支付中止");
        logMessage(m_context.failureDetail);
        return false;
    }
    QByteArray byteData(reinterpret_cast<const char *>(data), static_cast<qsizetype>(len));
    delete [] data;
    byteData.replace("GBK", "UTF-8");
    byteData.replace('\n', "");

    logMessage(_("正在打开支付页面..."));
    QDomDocument doc("tranData");
    if (!doc.setContent(byteData) || doc.documentElement().isNull()) {
        m_context.failureCategory = core::FailureCategory::Protocol;
        m_context.failureDetail = _("无法解析服务器返回的数据, 支付中止");
        logMessage(m_context.failureDetail);
        return false;
    }
    const QDomNodeList nodes = doc.documentElement().elementsByTagName(_("orderTimeoutDate"));
    if (nodes.isEmpty()) {
        m_context.failureCategory = core::FailureCategory::Protocol;
        m_context.failureDetail = _("无法找到支付截止时间, 支付中止");
        logMessage(m_context.failureDetail);
        return false;
    }

    const QStringList banks = bankIds();
    const net::ProtocolClient::ConfigSnapshot config = configSnapshot();
    // payMethod 来自配置绑定（枚举由 int 强转），损坏/手改的配置可能是
    // 负值。旧判断只查上界 < banks.size()，负值照样通过并导致 banks[-1] 越界。
    const int configuredMethod = static_cast<int>(config->paySetting.payMethod);
    const int payMethod = (configuredMethod >= 0 && configuredMethod < banks.size())
                              ? configuredMethod
                              : 0;

    param.put(_("tranData"), core::Encoded(m_context.payForm[_("tranData")].toByteArray().toPercentEncoding()));
    param.put(_("transType"), m_context.payForm[_("transType")].toString());
    param.put(_("channelId"), _("1"));
    param.put(_("appId"), m_context.payForm[_("appId")].toString());
    param.put(_("merSignMsg"), core::Encoded(m_context.payForm[_("merSignMsg")].toByteArray().toPercentEncoding()));
    param.put(_("merCustomIp"), core::Encoded(m_context.publicIp.toUtf8().toPercentEncoding()));
    param.put(_("orderTimeoutDate"), nodes.item(0).toElement().text());
    param.put(_("paymentType"), _("0"));
    param.put(_("bankId"), banks[payMethod]);
    param.put(_("businessType"), _("1"));

    sendPayRequest(HttpRequest::anonymousPost(url, param),
                [this](QNetworkReply *reply_) { payWebBusinessReply(reply_); });
    return true;
}

void PayClient::payWebBusinessReply(QNetworkReply *reply)
{
    // /pay/webBusiness 正常回包就是收银台 HTML，不是 JSON。
    // 这里只做传输层检查、原样读取正文；走 replyIsOk()/parseJson() 会把合法
    // 支付页误判成「非 JSON 响应」，打错误日志并给 EBADREPLY 计数。
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    // Content-Type 大小写归一并去空白。网关常回 "Text/Html; charset=utf-8"
    // 这类大小写/参数变体，旧的区分大小写前缀判断会把完整支付页误判成 NoPage。
    const QByteArray contentType =
        reply->rawHeader("Content-Type").trimmed().toLower();
    const bool isHtmlPage = replyCheck.isOk() && contentType.startsWith("text/html");
    const QByteArray html = replyCheck.isOk() ? reply->readAll() : QByteArray();
    const PayPageVerdict verdict =
        judgePayWebBusinessReply(replyCheck, isHtmlPage, html.isEmpty());

    http().resetRefererUrl();
    switch (verdict) {
    case PayPageVerdict::PageReady:
        publishPaymentPage(html);
        break;
    case PayPageVerdict::NoPage:
        advance(PayFlowEvent::NoPage);
        // NoPage 回 PayIdle 不进终态钩子，单独发可见失败事实。
        emit paymentFinished(m_flow.state(),
                             QString::fromLatin1(core::failureCategoryName(
                                 core::FailureCategory::Protocol)),
                             _("收银台没有返回可打开的支付页面，请稍后重试或手动支付"));
        break;
    case PayPageVerdict::TransportFailed:
        // 保留传输层分类与短说明，不把网络故障伪装成"无收银台"。
        fail(replyCheck.category,
             replyCheck.detail.isEmpty() ? _(
                 "支付页面请求失败，请检查网络连接后重试")
                                         : replyCheck.detail);
        break;
    case PayPageVerdict::Failed:
        // HTTP 4xx/5xx、重定向超限、JSON/编码异常都落到这里。
        // 保留传输层分类（5xx/429 常为 Transient），并给出用户可见的短说明，
        // 不再硬编码成 BusinessRejected 或静默吞掉。
        fail(replyCheck.isOk() ? core::FailureCategory::Protocol : replyCheck.category,
             replyCheck.detail.isEmpty()
                 ? _("支付出错，请前往12306网站或12306手机APP完成支付")
                 : replyCheck.detail);
        break;
    }
}

void PayClient::publishPaymentPage(const QByteArray &html)
{
    const QString cachePath = getAppCachePath();
    QTemporaryFile *tempFile = new QTemporaryFile(cachePath + _("/XXXXXX.html"));
    if (tempFile->open()) {
        const qint64 written = tempFile->write(html);
        tempFile->close();
        // 短写/不完整写入不能再当成功打开——否则用户看到半个支付页。
        // 未写满的全部按失败处理并交给 registry 立即回收（空/残文件不长期残留）。
        if (written == html.size() && written > 0) {
            m_tempFiles.add(tempFile, kTempFileLifetimeMs);
            m_context.pageUrl = QUrl::fromLocalFile(tempFile->fileName());
            advance(PayFlowEvent::Succeeded);
            return;
        }
        logMessage(_("无法完整写入支付页面数据，请前往12306网站或12306手机APP完成支付"));
        delete tempFile; // 析构即删除残文件，不进登记表
    } else {
        logMessage(_("打开支付页面失败，请前往12306网站或12306手机APP完成支付"));
        delete tempFile;
    }
    fail(core::FailureCategory::Fatal,
         _("支付页面不可用，请前往12306网站或12306手机APP完成支付"));
}

void PayClient::requestCqueryQueue()
{
    ReqParam param;
    QUrl url(_(CQUERYQUEUE));
    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { cqueryQueueReply(reply_); });
    logMessage(_("正在查询待支付候补订单..."));
}

void PayClient::cqueryQueueReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("查询待支付候补订单失败"));
        return;
    }
    // 顶层 status/messages/isRelogin 先分流；data.status 是候补单状态，
    // 由 judgeCandidateQueueReply 判定，二者不混淆。
    if (rejectQueryBusinessFailure(varMap, replyCheck, _("查询待支付候补订单失败"))) {
        return;
    }
    const QVariantMap data = varMap[_("data")].toMap();
    const QVariantMap order = data.value(_("order")).toMap();
    const QString reserveNo = order.value(_("reserve_no")).toString();
    const PayReplyVerdict verdict =
        judgeCandidateQueueReply(true, data[_("flag")].toBool(), data[_("status")].toInt(),
                                 !reserveNo.isEmpty());
    if (verdict == PayReplyVerdict::NoPending) {
        logMessage(_("当前没有待支付的候补订单"));
        advance(PayFlowEvent::NoPendingOrder);
        // 同上，NoPending 不进终态钩子，补结局事实。
        emit paymentFinished(m_flow.state(), QString(), _("当前没有待支付的候补订单"));
        return;
    }
    m_context.reserveNo = reserveNo;
    logMessage(_("查询到待支付的候补订单: ") + reserveNo);
    advance(PayFlowEvent::Succeeded);
}

void PayClient::requestCpayNoCompleteOrder()
{
    QUrl url(_(CPAYNOCOMPLETEORDER));
    ReqParam param;
    param.put(_("reserve_no"), m_context.reserveNo);
    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { cpayNoCompleteOrderReply(reply_); });
}

void PayClient::cpayNoCompleteOrderReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("候补订单支付失败，请手动支付"));
        return;
    }
    const bool status = varMap[_("status")].toBool();
    const QVariantMap data = varMap[_("data")].toMap();
    const bool flag = data[_("flag")].toBool();
    if (judgeCandidatePayReply(true, status, flag) != PayReplyVerdict::Proceed) {
        const QString detail = status
                                   ? _("候补订单支付失败: ") + data[_("msg")].toString()
                                   : _("候补订单支付失败，请手动支付");
        logMessage(detail);
        fail(core::FailureCategory::BusinessRejected, detail);
        return;
    }
    advance(PayFlowEvent::Succeeded);
}

void PayClient::requestCpayOrderInit()
{
    QUrl url(_(CPAYORDERINIT));
    ReqParam param;
    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { cpayOrderInitReply(reply_); });
}

void PayClient::cpayOrderInitReply(QNetworkReply *reply)
{
    // 同 payOrderInitReply：/afterNatePay/payOrderInit 正常回包也可能是 HTML，
    // 只做传输层检查，避免把合法 text/html 误判成非 JSON 而误停候补支付。
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("候补支付初始化失败"));
        return;
    }
    // 同普通支付，登录页 HTML 视为会话失效。
    if (looksLikeLoginPage(reply->readAll())) {
        if (m_sessionLostNotifier) {
            m_sessionLostNotifier();
        }
        fail(core::FailureCategory::SessionExpired, _("登录态已失效，请重新登录后再支付"));
        return;
    }
    advance(PayFlowEvent::Succeeded);
}

void PayClient::requestCpayCheck()
{
    QUrl url(_(CPAYCHECK));
    ReqParam param;
    sendPayRequest(HttpRequest::post(url, param),
                [this](QNetworkReply *reply_) { cpayCheckReply(reply_); });
    logMessage(_("正在主动唤起支付..."));
}

void PayClient::cpayCheckReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        fail(replyCheck.category, _("候补支付检查失败"));
        return;
    }
    // 同普通支付，业务拒绝/会话失效/空 payForm 统一前置识别。
    if (rejectQueryBusinessFailure(varMap, replyCheck, _("候补支付检查失败"))) {
        return;
    }
    const QVariantMap payForm = varMap.value(_("data")).toMap().value(_("payForm")).toMap();
    if (payForm.value(_("tranData")).toString().isEmpty()) {
        fail(core::FailureCategory::Protocol, _("候补支付表单数据缺失，支付中止"));
        return;
    }
    m_context.payForm = payForm;
    advance(PayFlowEvent::Succeeded);
    // 同 payCheckNewReply，IP 失败先到也要补发，避免候补直连卡死。
    if (m_context.ipCompleted || m_context.hasPublicIp()) {
        advance(PayFlowEvent::IpReady);
    }
}
