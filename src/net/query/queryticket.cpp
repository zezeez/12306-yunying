#include "net/query/queryticket.h"
#include "net/transport/httptransport.h"
#include "net/query/queryprotocolstate.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"
#include "core/domain/passenger_type.h"
#include "core/domain/query_date.h"
#include "core/selection/analysis_batch.h"
#include "net/common/endpoints.h"
#include "net/net_meta_types.h"
#include "net/common/processlatency.h"
#include <QFile>
#include <QJsonDocument>
#include <QUrl>
#include <QNetworkReply>
#include <QThread>

using net::http::HttpRequest;


QueryTicket::QueryTicket(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                         SessionData &sessionData, net::QueryProtocolState &state,
                         std::function<void()> requestStationNames,
                         std::function<void(const QString &)> publishLocalStationNames)
    : IQueryService(),
      net::ProtocolClient(http, metrics, log),
      sessionData(sessionData),
      m_state(state),
      m_requestStationNames(std::move(requestStationNames)),
      m_publishLocalStationNames(std::move(publishLocalStationNames))
{
    // 跨线程排队信号用到的元类型统一在 net::registerNetMetaTypes() 注册。
    net::registerNetMetaTypes();
    // 冻结车次表现由 FrozenTrainService 订阅 QueryProtocolState 并推送快照，
    // 查票域不再持有冻结相关命令或信号。
    // 这几个载荷也是结构化类型，同样要注册过，否则排队连接会静默丢掉信号。
    // （统一在 net::registerNetMetaTypes() 注册）
}

QueryTicket::~QueryTicket()
{
}

net::ProtocolClient::ConfigSnapshot QueryTicket::config() const
{
    return configSnapshot();
}

void QueryTicket::leftTicketInit()
{
    if (!requireNetworkThread("leftTicketInit")) {
        return;
    }

    QUrl url(_(LEFTTICKETINIT));
    http().send(HttpRequest::query(url), [this](QNetworkReply *reply_) { leftTicketInitReply(reply_); });
}

void QueryTicket::preconnectTicketHost()
{
    if (!requireNetworkThread("preconnectTicketHost")) {
        return;
    }
    http().preconnect(QUrl(_(LEFTTICKETINIT)));
}

void QueryTicket::leftTicketInitReply(QNetworkReply *reply)
{
    QString &station_version = sessionData.mutableStationCodeVersion();
    QString k(_("station_name.js?station_version="));
    QString r;
    int pos, pos2;

    // /leftTicket/init 返回的本来就是 HTML，里面嵌着 station_name.js 的版本号。
    // 这里要的是 HTML 正文，不能走 replyIsOk()/parseJson()：那会把 text/html
    // 判成 "非 JSON 响应"，误打错误日志并给 EBADREPLY 计数。正文正本来就是 HTML，
    // 只做传输层检查即可；失败时仍保留下面的本地缓存分支。
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (replyCheck.isOk()) {
        r = QString::fromUtf8(reply->readAll());
    }
    if (!r.isEmpty()) {
        pos = static_cast<int>(r.indexOf(k));
        if (pos != -1) {
            pos2 = static_cast<int>(r.indexOf('"', pos + k.length()));
            if (pos2 != -1) {
               station_version = r.sliced(pos + k.length(), pos2 - (pos + k.length()));
            }
        }
    }

    // 本地缓存分支此前在网络线程读盘并把正文交给同步解析，与远端分支的
    // QtConcurrent 卸载路径不一致。现在只把路径交给支撑域，读盘 + 整表解析
    // 都在工作线程完成；回包线程只做一次 exists() 判断。
    const QString stationFile = sessionData.stationNameFilePath();
    if (!QFile::exists(stationFile)) {
        if (m_requestStationNames) {
            m_requestStationNames();
        }
    } else if (m_publishLocalStationNames) {
        m_publishLocalStationNames(stationFile);
    }
}

namespace {

// m_ticketQueryState 的三个取值。A2 后正常路径由 app 侧控制器占位，net 这里
// 只从 Idle 收到投递后转 InFlight；Claimed 仅保留给 net 自测/直调路径。
enum TicketQueryState : int {
    TicketQueryIdle = 0,
    TicketQueryClaimed = 1,
    TicketQueryInFlight = 2,
};

} // namespace

bool QueryTicket::requireNetworkThread(const char *entry) const
{
    // M1/A6：统一委托 ProtocolClient 基类守卫（debug 断言 + release 拒绝/日志），
    // 保持与 PayClient/LoginClient/SupportClient 同一口径。
    return ProtocolClient::requireNetworkThread(this, entry, "QueryTicket");
}

bool QueryTicket::tryBeginTicketQuery()
{
    // 只从 Idle 抢占：在途或已被占位都拒绝。net 内部/测试探针，只碰原子量。
    int expected = TicketQueryIdle;
    return m_ticketQueryState.compare_exchange_strong(
        expected, TicketQueryClaimed, std::memory_order_acq_rel);
}

void QueryTicket::queryTicket(const core::analysis::AnalysisRequest &input)
{
    if (!requireNetworkThread("queryTicket")) {
        return;
    }

    // 单飞：轮询间隔可能短于一次慢请求，叠加的请求会让旧结果覆盖新结果，
    // 也容易被 12306 限流。上一轮没回来就跳过这一拍。
    // A2 后正常路径从 Idle 直接转 InFlight；Claimed 兼容 net 自测的直调路径。
    int expected = TicketQueryClaimed;
    if (!m_ticketQueryState.compare_exchange_strong(
            expected, TicketQueryInFlight, std::memory_order_acq_rel)) {
        expected = TicketQueryIdle;
        if (!m_ticketQueryState.compare_exchange_strong(
                expected, TicketQueryInFlight, std::memory_order_acq_rel)) {
            return;
        }
    }
    // 这一轮的所有可变状态都装进独立 context，handler 按值持有它。
    // 上一轮的迟到回包（尤其是重定向重放）带着自己的 context 进来，身份
    // 不匹配就会被拒，不会读到本轮输入，也不会释放本轮的名额。
    auto ctx = std::make_shared<TicketQueryContext>();
    ctx->input = input;                 // 冻结界面在发起时的选择
    ctx->handle = std::make_shared<net::http::RequestHandle>();
    m_activeTicketQuery = std::move(ctx);
    const TicketQueryContextPtr active = m_activeTicketQuery;

    QUrl url;
    // 拷贝一份：快照对象在离开作用域后就没人持有了，配置值要随请求一起存活。
    const ProtocolClient::ConfigSnapshot cfg = config();
    const UserConfig uc = cfg->getUserConfig();
    QString args;

    const bool studentTicket =
        core::studentTicketEnabled(cfg->grabSetting.isStudent, uc.tourDate);
    args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=%4")
               .arg(uc.tourDate, uc.staFromCode, uc.staToCode, core::queryPurposeCodes(studentTicket));
    url.setUrl(m_state.leftTicketUrl() + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    HttpRequest request = HttpRequest::query(url, headers,
                                             net::http::queryCookieScope(uc.anonymousQuery));
    // T5：抢票轮询按节拍收紧空闲传输超时，避免黑洞节点占住单飞名额满 10s。
    if (input.transferTimeoutMs > 0) {
        request.transferTimeoutMs = input.transferTimeoutMs;
    }
    request.handle = active->handle;
    // handler 捕获的是这一轮的 context，不是类成员：即使身份已失效，迟到
    // 回包也只会被 queryTicketReply 拒绝，绝不会污染新的一轮。
    http().send(request, [this, active](QNetworkReply *reply_) {
        queryTicketReply(active, reply_);
    });
}

void QueryTicket::cancelTicketQuery()
{
    if (!requireNetworkThread("cancelTicketQuery")) {
        return;
    }

    // 网络线程入口（界面经 NetworkExecutor::post 投递）。abort 的是句柄指向的
    // 当前活动 hop —— 重定向后的真实在途请求，而不是已经结束的首发 reply。
    // 本轮 context 标记 canceled：它自己的迟到回包因此不再触发分析；清理本轮
    // context 也让任何更早的回包因身份不匹配被拒。
    TicketQueryContextPtr active = m_activeTicketQuery;
    m_activeTicketQuery.reset();
    if (active) {
        active->canceled = true;
        if (active->handle) {
            active->handle->abortActive();
            active->handle->clear();
        }
    }
    m_ticketQueryState.store(TicketQueryIdle, std::memory_order_release);
}

bool QueryTicket::isTicketQueryInFlight() const
{
    return m_ticketQueryState.load(std::memory_order_acquire) != TicketQueryIdle;
}

void QueryTicket::queryTicketReply(const TicketQueryContextPtr &ctx, QNetworkReply *reply)
{
    // 身份校验先行：只有"当前这一轮"的回包才能释放单飞名额、清槽并产生事实。
    // 重定向重放的迟到回包、已取消请求的 abort 回调、被新一轮覆盖的旧回包，
    // 都会带着不同的 context 进来 —— 直接拒绝，绝不碰名额、状态或其他轮次。
    const TicketQueryContextPtr active = m_activeTicketQuery;
    if (!active || active != ctx) {
        return;
    }
    // 走到这里就是本轮的唯一终态：释放名额，让下一拍轮询能进来。
    m_activeTicketQuery.reset();
    if (ctx->handle) {
        ctx->handle->clear();
    }
    m_ticketQueryState.store(TicketQueryIdle, std::memory_order_release);
    if (ctx->canceled) {
        // 取消路径已在本轮 context 上置位；abort 后送达的回调不再分析。
        return;
    }

    // 余票查询专用解析：与 replyIsOk 共用全部分类逻辑，但成功路径直接交出
    // QJsonDocument，不让巨大的 data.result/data.map 走 toVariant() 全树转换。
    // varMap 仍填顶层小字段，下面的 status/messages/c_url 读取逻辑不变。
    QVariantMap varMap;
    QJsonDocument doc;
    const core::ReplyResult replyCheck = http().replyIsOkDocument(reply, doc, varMap);
    if (!replyCheck.isOk()) {
        // 失败也是一条事实：带级别与可重试标志发给界面，由它清忙态并落横幅。
        emit queryFailed(ctx->input.generation,
                         core::FeedbackMessage{_("查询失败：%1").arg(replyCheck.detail),
                                               core::FeedbackSeverity::Error,
                                               replyCheck.isRetryable()});
        return;
    }
    //qDebug() << varMap;

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            logMessage(_("查询失败，原因: %1").arg(messages[0]));
            emit queryFailed(ctx->input.generation,
                             core::FeedbackMessage{messages[0], core::FeedbackSeverity::Error,
                                                   true});
        } else {
            // R2-L3/F06：status=false 且 messages 为空时也必须发终态事实。
            // 旧实现只在 messages 非空时发 queryFailed，空消息时界面保持"查询中"
            // 直到 15s 看门狗误报超时。这里给出默认文案，立即清忙态。
            emit queryFailed(ctx->input.generation,
                             core::FeedbackMessage{_("余票查询未成功，请重试"),
                                                   core::FeedbackSeverity::Error, true});
        }
        QString queryUri = varMap[_("c_url")].toString();
        int idx = static_cast<int>(queryUri.indexOf('?'));
        if (idx != -1) {
            QString s = queryUri.first(idx);
            m_state.setLeftTicketUrl(_(BASEURL PUBLICNAME) + '/' + s);
        }
        return;
    }
    // 直接从 JSON 文档解析 data 节点：不再把几百个车次行 + 站名表转成 QVariant 树。
    const core::TicketQueryResult parsed = core::TicketQueryResult::parseDocument(doc);

    // 回包与分析在同一次调用里完成：先把这一份数据分成可预订/候选行，
    // 再补上界面发起查询时冻结的选择与配置，交给唯一的 analyzeBatch() 入口。
    // 界面不再因为「要分析结果」而另发一条通知，也没有机会在半路读到旧选择。
    core::analysis::TicketQueryAnalysis analysis;
    // 输入全部来自本轮冻结的 context，绝不回读可能被下一轮覆盖的成员。
    analysis.generation = ctx->input.generation;
    analysis.result = parsed;
    analysis.grabMode = ctx->input.grabMode;
    analysis.onlyCandidate = ctx->input.onlyCandidate;

    if (!parsed.isEmpty()) {
        const core::analysis::TicketRows rows =
            core::analysis::selectTicketRows(parsed, ctx->input.wantCandidate);
        analysis.availableTrain = rows.available;

        core::analysis::AnalysisRequest request = ctx->input;
        // canBooking 只有回包后才知道，在这里补上最终的选车开关。
        request.wantTicket = ctx->input.wantTicket && rows.canBooking > 0;
        request.ticketSnapshot.trains = core::trainRowsFromLists(rows.available);
        request.ticketSnapshot.stationMap = parsed.stationMap;
        request.candidateSnapshot.trains = core::trainRowsFromLists(rows.candidate);
        request.candidateSnapshot.stationMap = parsed.stationMap;
        // 冻结车次只有网络线程这一份权威状态（订单流写入、超时移除都在这里）。
        // 界面不再维护镜像，也就不存在"界面快照落后于冻结表"的窗口。
        const QSet<core::TrainIdentifyKey> frozenTrains = m_state.frozenTrain().snapshot();
        request.ticketSnapshot.context.frozenTrains = frozenTrains;
        request.candidateSnapshot.context.frozenTrains = frozenTrains;
        // 乘车人完整资料同样只有网络线程这一份权威（登录回包写入 sessionData）。
        // 界面只传"选了谁的姓名"，证件号/证件类型等敏感字段在这里按值补进快照，
        // 避免界面镜像与网络权威之间的时序窗口。
        const QVector<core::Passenger> passengers = sessionData.passengers();
        request.ticketSnapshot.context.allPassengers = passengers;
        request.candidateSnapshot.context.allPassengers = passengers;
        // A5：只记录 Analyse（analyzeBatch）本身的耗时；解析、选行与快照补齐
        // 不计入。守卫在该作用域末尾析构，超过 10ms 经 LogBus 告警。
        {
            net::ProcessLatencyGuard latency(logBus(),
                                             QStringLiteral("Analyse(analyzeBatch)"));
            analysis.outcome = core::analysis::analyzeBatch(request);
        }
    }
    emit ticketAnalysisReady(analysis);
    // 收敛：命令组装与执行都留在网络线程。analysis 与冻结的 ctx->input 都是
    // 纯值，buildFlowCommands 不回读界面；NetworkStack 在本线程内直连订单流。
    // 非抢票（grabMode=false）时 outcome 不会 attempt，自然产出空命令。
    const core::analysis::FlowCommands commands =
        core::analysis::buildFlowCommands(analysis, ctx->input);
    if (!commands.empty()) {
        emit flowCommandsReady(commands);
    }
}

void QueryTicket::queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType)
{
    if (!requireNetworkThread("queryTrainStopStation")) {
        return;
    }

    QUrl url;
    QString argsStr;

    if (args.size() < 4)
    {
        return;
    }
    argsStr = _("?train_no=%1&from_station_telecode=%2&to_station_telecode=%3&depart_date=%4")
               .arg(args[0], args[1], args[2], args[3]);
    url.setUrl(_(QEURYTRAINSTOPSTATION) + argsStr);
    // R2-P2-10：冻结本通道代次，迟到回包在入口按 serial 丢弃。
    const quint64 serial = m_stopStation.begin();
    http().send(HttpRequest::get(url, queryType), [this, serial](QNetworkReply *reply_) {
        queryTrainStopStationReply(reply_, serial);
    });
}

void QueryTicket::queryTrainStopStationReply(QNetworkReply *reply, quint64 serial)
{
    if (!m_stopStation.isCurrent(serial)) {
        return;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
    {
        // P1-18：失败也是事实。此前这里直接 return，界面一直停在"查看经停"
        // 的静默态，既没有加载态也没有错误提示。带简短原因发出去，由界面
        // 决定是否提示；detail 已经是安全的短说明，不含响应体/凭据。
        const QString reason = replyCheck.detail.isEmpty()
            ? _("停靠站查询失败")
            : _("停靠站查询失败：%1").arg(replyCheck.detail);
        emit stopStationFailed(reason);
        return;
    }
    //qDebug() << varMap;

    enum QUERYTYPE queryType = static_cast<enum QUERYTYPE>(reply->request().attribute(QNetworkRequest::User).toInt());
    // 中间站（经停分析）的请求现在由 MidTrainQuery 自己发、自己收，
    // 这里只剩界面的「查看经停」路径。
    Q_UNUSED(queryType);
    // 经停站表在 net 层解包成 core::StopStationTable：界面不再自己摸
    // "data"→"data" 这两层键，也不再逐行取 station_no 这些字符串。
    emit stopStationResultReceived(core::StopStationTable::parse(varMap));
}

// ---- 以下从 NetHelper 迁入：乘车人、起售、临客时刻、冻结车次 ----
void QueryTicket::restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                         const QMap<QString, QString> &trainNoMap,
                                         const QList<QString> &selectedSeatType,
                                         int passengerCount)
{
    if (!requireNetworkThread("restartMidStationQuery")) {
        return;
    }
    if (m_restartMidStation) {
        m_restartMidStation(selectedTrains, trainNoMap, selectedSeatType, passengerCount);
    }
}

