#include "net/networkstack.h"
#include <QFile>
#include <QHostAddress>
#include <QThreadPool>

#include "net/cdn/cdnproxy.h"
#include "net/cdn/cdnprobe.h"
#include "net/cdn/dns_a.h"
#include "net/cdn/iplocation.h"
#include "net/transport/httptransport.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/ipayservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/isupportservice.h"
#include "net/login/loginclient.h"
#include "net/query/midstation.h"
#include "net/transport/networkexecutor.h"
#include "net/query/queryprotocolstate.h"
#include "net/common/netmetrics.h"
#include "net/orderflow/orderflowimpl.h"
#include "net/pay/payclient.h"
#include "net/stun/stunclient.h"
#include "net/query/queryticket.h"
#include "net/support/supportclient.h"
#include "net/transport/tempfileregistry.h"

#include "core/session/sessiondata.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include "net/common/endpoints.h"

#include <QDebug>
#include <QMetaObject>
#include <QThread>
#include <QTimer>

#include <utility>

namespace net {

NetworkStack::NetworkStack(core::LogBus &logBus, net::PresentationMessages messages,
                           ConfigProvider configProvider,
                           std::function<bool()> beforePostHook,
                           QObject *parent)
    : QObject(parent)
    , m_logBus(logBus)
    , m_messages(std::move(messages))
{
    // 评审 10：这些 unique_ptr 持有的 QObject（QNetworkAccessManager、CookieJar、
    // 多个 QTimer）的线程亲和性取构造线程，之后不会 moveToThread。若调用方给了
    // 一个属于别的线程的 parent，子对象亲和性会与它不一致。release 下 Q_ASSERT
    // 会被裁掉，所以这里用 qFatal 做真正生效的检查。
    if (parent != nullptr && parent->thread() != QThread::currentThread()) {
        qFatal("NetworkStack must be constructed in the thread that will own it; "
               "the supplied parent belongs to a different thread");
    }

    // 构造顺序即依赖顺序：状态 → 指标 → 传输 → 查票 → 支撑 → 支付 → 登录 → 订单流。
    // 订单流门面依赖 login/query/pay 三个接口，所以必须最后建。
    // 跨线程投递前的准备由组合根装配：界面线程发命令时按版本把活配置发布成只读快照。
    // 调度器只认一个 std::function，不认识 AppConfig；钩子由 app/main.cpp 构造并注入，
    // 只在调用方（界面）线程执行，恰好满足"活配置只能由界面线程读写"的约束。
    // T4：钩子改为构造期常量，删除 setBeforePostHook + CAS，消除写入窗口；
    // 钩子现在返回 bool，拒绝刷新时由调度器写可诊断日志。
    m_executor.reset(new NetworkExecutor(std::move(beforePostHook), &m_logBus, this));
    m_state.reset(new QueryProtocolState(_(QUERYTICKETBASEURL)));
    // 冻结表的 1Hz 驱动放在 net 层：core::FrozenTrain 是纯值类型，不携带
    // QObject 线程亲和性。NetworkStack 构造于网络线程，计时器也在该线程触发。
    m_frozenTimer.reset(new QTimer(this));
    m_frozenTimer->setInterval(1000);
    m_state->setFrozenTimerStarter([this]() {
        if (m_frozenTimer && !m_frozenTimer->isActive()) {
            m_frozenTimer->start();
        }
    });
    connect(m_frozenTimer.get(), &QTimer::timeout, this, [this]() {
        if (!m_state || !m_frozenTimer) {
            return;
        }
        if (!m_state->tickFrozenTrains()) {
            m_frozenTimer->stop();
        }
    });
    m_session.reset(new SessionData);
    m_tempFiles.reset(new TempFileRegistry);
    m_metrics.reset(new NetMetrics(this));

    // CDN 运行时先于 HttpTransport 建立：QNAM 的 proxy factory 在网络线程构造期
    // 就拿到它，之后只读写原子状态，不跨线程触碰 QProcess。
    m_cdnRuntime.reset(new cdn::Runtime(this));
    m_cdnProber.reset(new cdn::Prober(&m_logBus, cdn::Prober::Probe(), cdn::kProbeTimeoutMs, this));
    m_cdnTestProber.reset(new cdn::Prober(&m_logBus, cdn::Prober::Probe(), cdn::kProbeTimeoutMs, this));
    m_cdnDns.reset(new cdn::DnsResolver(&m_logBus, cdn::DnsResolver::Querier(), 3000, this));
    m_ipLocation.reset(new cdn::IpLocationResolver(&m_logBus,
                                                   cdn::IpLocationResolver::Fetcher(),
                                                   3000, this));
    m_cdnProxy.reset(new cdn::Controller(*m_cdnRuntime, &m_logBus, QString(), this));
    // M-7：代理生命周期观察者。READY → Applied；找不到助手/启动失败/超时/
    // 异常退出 → StartFailed。代次校验与一次性消费由 onCdnProxyStateChanged 负责。
    m_cdnProxy->setStateNotifier(
        [this](bool ready, const QString &detail) { onCdnProxyStateChanged(ready, detail); });

    m_http.reset(new HttpTransport(*m_metrics, m_logBus, m_cdnRuntime.get()));

    // 查票域需要两个兄弟域的动作，用回调注入而不是反向指针：
    // 「拉车站名文件」「发布车站名正文」属于支撑域，「取当前选中的乘车人快照」
    // 属于订单流的选择快照。
    m_query.reset(new QueryTicket(
        *m_http, *m_metrics, m_logBus, *m_session, *m_state,
        [this]() {
            if (m_support) {
                m_support->getStationNameTxt();
            }
        },
        [this](const QString &filePath) {
            if (m_support) {
                m_support->publishStationNamesFromFile(filePath);
            }
        },
        [this]() -> QList<core::Passenger> {
            return m_orderFlow ? m_orderFlow->grabSelectionItems() : QList<core::Passenger>();
        }));

    m_support.reset(new SupportClient(*m_http, *m_metrics, m_logBus, *m_session));
    // T5：本地缓存损坏/为空时重新下载；SupportClient 内已做单飞防并发。
    connect(m_support.get(), &SupportClient::stationCacheInvalidated,
            m_support.get(), &SupportClient::getStationNameTxt);
    m_stun.reset(new StunClient(m_logBus, this));
    m_pay.reset(new PayClient(*m_http, *m_metrics, m_logBus, *m_tempFiles, *m_stun));
    m_login.reset(new LoginClient(*m_http, *m_metrics, m_logBus, *m_session, *m_state));
    m_orderFlow.reset(new OrderFlowService(*m_http, *m_metrics, m_logBus, *m_session, *m_state,
                                           *m_login, *m_query, *m_pay, m_messages));
    m_midTrain.reset(new MidTrainQuery(
        *m_http, *m_metrics, m_logBus, *m_session, *m_state,
        [this](const net::MidStationNotice &notice, const QUrl &url) {
            if (m_support) {
                m_support->publishNotification(notice, url);
            }
        }));

    // M2：配置快照提供者由组合根（app/main.cpp）构造并注入。net 域对象一律经
    // ProtocolClient::configSnapshot() 取值，不再各自直读全局单例；provider 返回的
    // shared_ptr 指向已发布快照，跨线程只读、无数据竞争。
    // 评审 7：provider 是强依赖，装配遗漏必须在构造时就暴露（release 也生效），
    // 不能等到某条命令读配置时才静默用空值发请求。
    if (!configProvider) {
        qFatal("NetworkStack: no config provider injected by the composition root; "
               "every command needs a real ConfigSnapshot");
    }
    m_query->setConfigProvider(configProvider);
    m_pay->setConfigProvider(configProvider);
    m_login->setConfigProvider(configProvider);
    m_support->setConfigProvider(configProvider);
    m_midTrain->setConfigProvider(configProvider);
    m_orderFlow->setConfigProvider(configProvider);

    // 令牌的单向通道：订单流是唯一生产者，查票/支付是消费者。
    // 用弱连接读订单流的本轮令牌，查票域不再直接持有 SessionData 的提交暂存。
    m_query->setSubmitTokenProvider([this]() -> QString {
        return m_orderFlow ? m_orderFlow->orderRuntime().repeatSubmitToken : QString();
    });

    // 经停查询的执行者就位后再把入口交给查票域。
    m_query->setMidStationRestarter([this](const QList<core::TrainIdentifyKey> &selectedTrains,
                                           const QMap<QString, QString> &trainNoMap,
                                           const QList<QString> &selectedSeatType,
                                           int passengerCount) {
        restartMidStationQuery(selectedTrains, trainNoMap, selectedSeatType, passengerCount);
    });

    // 冻结车次只保留网络线程这一份权威状态（SelectionContext 在回包分析时
    // 由 QueryTicket 填入）。界面不再维护镜像，因此没有需要同步的信号。

    wireDomainCollaboration();

    // T14：本地 station_name.js 的读盘/解析与建索引在启动时立即并行展开，
    // 不等 leftTicketInit 回包；登录后的 leftTicketInit 只负责校验版本与
    // 首次下载，不再把"目录未就绪"窗口拉长一整个 RTT。
    const QString localStationFile = m_session->stationNameFilePath();
    if (QFile::exists(localStationFile) && m_support) {
        m_support->publishStationNamesFromFile(localStationFile);
    }
}

NetworkStack::~NetworkStack()
{
    // 评审 10：把"必须在所属线程析构"从注释契约变成强制约束。
    // shutdown() 虽会对非本线程调用做 BlockingQueuedConnection 校正，但那是给
    // "显式 shutdown()" 用的；析构路径不能依赖它——一旦目标线程事件循环已停
    // （例如退出顺序被改错），BlockingQueued 会永久死锁；而且 ~NetworkStack 的
    // 函数体一旦退出，编译器接着析构那些 unique_ptr 成员，若当前不是所属线程，
    // QNAM/QTimer 就会在错误线程销毁（Qt 未定义行为）。因此在进入函数体的第一
    // 件事就 fail-fast。release 下 Q_ASSERT 会被裁掉，故用 qFatal 真正生效。
    if (QThread::currentThread() != thread()) {
        qFatal("NetworkStack must be destroyed in its owning thread (the thread that "
               "constructed it); post the delete to that thread instead");
    }
    shutdown();
}

IOrderFlowService *NetworkStack::orderFlowService() const
{
    return m_orderFlow.get();
}

IQueryService *NetworkStack::query() const
{
    return m_query.get();
}

ILoginService *NetworkStack::login() const
{
    return m_login.get();
}

IPayService *NetworkStack::pay() const
{
    return m_pay.get();
}

ISupportService *NetworkStack::support() const
{
    return m_support.get();
}

void NetworkStack::establishAnonymousSession(bool anonymousQuery)
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("匿名会话引导入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    m_http->establishAnonymousSession(anonymousQuery);
}

void NetworkStack::finishCdnApply(std::uint64_t serial, CdnApplyResult::Status status,
                                  const QStringList &addresses, const QString &detail)
{
    // 代次校验后取走并清空：终态恰好回传一次，后续迟到事件无处可去。
    // ProbePassed 只是中间态：保留 done 与等待代次，让代理 READY/失败观察者
    // 补报 Applied / StartFailed；否则 UI 会一直停在"等待就绪确认…"直到超时。
    if (!m_cdnApplyDone || !m_cdnApplyToken.isCurrent(serial)) {
        return;
    }
    const bool finalStatus = status != CdnApplyResult::Status::ProbePassed;
    std::function<void(const CdnApplyResult &)> done;
    if (finalStatus) {
        done = std::move(m_cdnApplyDone);
        m_cdnApplyDone = nullptr;
        m_cdnProxyWaitSerial = 0;
    } else {
        done = m_cdnApplyDone;
    }
    done(CdnApplyResult{status, addresses, detail});
}

void NetworkStack::onCdnProxyStateChanged(bool ready, const QString &detail)
{
    // 只回应「已报 ProbePassed、正在等代理收口」的那一轮应用。done 已被
    // 终态取走（或其他轮次）时这里是空操作。
    if (!m_cdnApplyDone || m_cdnProxyWaitSerial == 0) {
        return;
    }
    const std::uint64_t serial = m_cdnProxyWaitSerial;
    m_cdnProxyWaitSerial = 0;
    finishCdnApply(serial,
                   ready ? CdnApplyResult::Status::Applied
                         : CdnApplyResult::Status::StartFailed,
                   m_cdnConfigAddresses, detail);
}

void NetworkStack::applyCdnConfig(bool enabled, int port, const QString &ipText,
                                  std::function<void(const CdnApplyResult &)> done)
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("CDN 配置入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }

    // M-7：新一轮应用作废旧轮次；探测/代理失败后重试绝不因代次过期被吞。
    m_cdnApplyDone = std::move(done);
    const std::uint64_t applySerial = m_cdnApplyToken.begin();
    m_cdnProxyWaitSerial = 0;

    // 关闭时不需要解析历史文本：避免旧配置里的无效 IP 每次启动都刷一条告警。
    cdn::Config config;
    QString parseError;
    if (enabled) {
        config = cdn::parseConfig(ipText, true, port, &parseError);
        if (!parseError.isEmpty()) {
            m_logBus.post(parseError);
        }
    }

    // #9 / M-05：缓存只记录「已生效配置」而非「本次请求配置」，并且只有在代理
    // 确实处于生效状态时才短路。端口框多次点应用、节点下拉框重复选中、启动恢复
    // 等路径不会重复探测重启；而探测失败、助手找不到/崩溃/被杀后再次点「应用节点」
    // 必须重新探测重启，绝不静默返回。
    const bool sameConfig = m_cdnConfigInitialized && m_cdnConfigEnabled == config.enabled
        && m_cdnConfigPort == config.port && m_cdnConfigAddresses == config.addresses;
    const bool proxyActive = !config.enabled
        || (m_cdnProxy != nullptr && m_cdnProxy->isRunning()
            && m_cdnRuntime != nullptr && m_cdnRuntime->enabled());
    // M-3：启用探测在途时不能短路。缓存里的「已生效配置」在探测通过前不变，
    // 于是「禁用」请求会与缓存的禁用态相同而命中短路：在途探测没被取消，
    // 探测完成后回调仍属当前代次，代理被静默启动（界面却显示已关闭）。
    if (sameConfig && proxyActive && !m_cdnProbePending) {
        // M-7：配置确实已生效，报告真实状态而非「已提交」。
        finishCdnApply(applySerial,
                       config.enabled ? CdnApplyResult::Status::Applied
                                      : CdnApplyResult::Status::Disabled,
                       config.enabled ? m_cdnConfigAddresses : QStringList(),
                       QString());
        return;
    }

    // 直连配置无需探测，可立即认定为已生效；启用配置要等探测通过后才写缓存。
    if (!config.enabled) {
        m_cdnConfigInitialized = true;
        m_cdnConfigEnabled = false;
        m_cdnConfigPort = config.port;
        m_cdnConfigAddresses.clear();
    }

    // 每次配置真正变化才作废上一轮探测：迟到的结果不能启动已经关掉的代理。
    m_cdnGeneration.invalidate();
    const std::uint64_t generation = m_cdnGeneration.value();
    if (m_cdnProber) {
        m_cdnProber->cancel();
    }
    // 探测已被取消：清标记，禁用态后续请求可正常短路。
    m_cdnProbePending = false;

    // T15：探测用独立 QSslSocket 直连，不经过代理，因此启用/改配时不再先杀旧
    // 代理再探测；探测通过后由 Controller::apply 在同端口走 stdin SET 热更新，
    // 只有端口变化才重启子进程，避免 ~1.5s 空窗中断在途抢票请求。
    // 关键：这里与探测完成回调都不得调用 QNetworkAccessManager::clearConnectionCache()。
    // 该 API 会销毁 QNAM 的内部网络线程，把此刻所有在途请求以
    // QNetworkReply::OperationCanceledError（错误 5）中断——启动期紧跟本投递之后的
    // 登录初始化请求（login.html / login/conf / leftTicketInit）就是这样被误杀，
    // 表现为日志里"CDN 代理进程已启动"之后三个 12306 请求同时 Operation canceled、
    // 紧接着"登录失败"。ProxyFactory 在每个请求发起时动态读取 Runtime，切换后
    // 新请求自然走新通道；Qt 连接缓存的键含 proxy，直连连接不会被复用到代理请求，
    // 因此无需清缓存，也绝不该用会中断在途请求的 API 来"清连接"。
    if (!config.enabled) {
        if (m_cdnProxy) {
            m_cdnProxy->stop();
        }
        // M-7：关闭与解析失败在这里区分——parseConfig 非法时 config.enabled
        // 已被置 false，但错误文本非空。
        finishCdnApply(applySerial,
                       enabled ? CdnApplyResult::Status::ParseError
                               : CdnApplyResult::Status::Disabled,
                       QStringList(), parseError);
        return;
    }

    m_logBus.post(QObject::tr("正在测试 %1 个 CDN 节点（每个最长 %2 ms）...")
                      .arg(config.addresses.size()).arg(cdn::kProbeTimeoutMs));
    if (!m_cdnProber) {
        m_cdnConfigInitialized = true;
        m_cdnConfigEnabled = config.enabled;
        m_cdnConfigPort = config.port;
        m_cdnConfigAddresses = config.addresses;
        // M-7：先挂等待标记再提交代理（同步失败可直接消费终态），再报 ProbePassed。
        m_cdnProxyWaitSerial = applySerial;
        if (m_cdnProxy) {
            m_cdnProxy->apply(config);
        }
        finishCdnApply(applySerial, CdnApplyResult::Status::ProbePassed,
                       config.addresses, QString());
        return;
    }

    m_cdnProbePending = true;
    m_cdnProber->start(config.addresses, [this, generation, applySerial, config](const QStringList &available) {
        if (!m_cdnGeneration.isCurrent(generation) || m_shutdown) {
            return;
        }
        m_cdnProbePending = false;
        cdn::Config tested = config;
        tested.addresses = available;
        if (available.isEmpty()) {
            tested.enabled = false;
            // 探测失败不能把请求配置写进缓存，否则网络恢复后重试会被短路吞掉。
            m_cdnConfigInitialized = false;
            m_logBus.post(QObject::tr("没有可用的 CDN 节点，请求保持直连"));
            // M-7：探测失败是真实终态，回传给设置页而不是只写日志。
            finishCdnApply(applySerial, CdnApplyResult::Status::ProbeFailed,
                           QStringList(), QString());
        } else {
            // 探测通过并即将提交给 Controller，才把这份配置记为已生效。
            // Controller 若随后启动失败，其 runtime 仍为 false，下次 apply 不会短路。
            m_cdnConfigInitialized = true;
            m_cdnConfigEnabled = true;
            m_cdnConfigPort = tested.port;
            m_cdnConfigAddresses = available;
            m_logBus.post(QObject::tr("CDN 节点测试通过：启用 %1 个可用节点")
                              .arg(available.size()));
        }
        if (!available.isEmpty()) {
            // M-7：先挂等待标记再提交代理——若代理同步失败（如助手不存在），
            // StartFailed 立即消费本轮终态；否则 ProbePassed 先报，等 READY
            // 或失败观察者补报 Applied / StartFailed。
            m_cdnProxyWaitSerial = applySerial;
        }
        if (m_cdnProxy) {
            m_cdnProxy->apply(tested);
        }
        if (!available.isEmpty()) {
            finishCdnApply(applySerial, CdnApplyResult::Status::ProbePassed,
                           available, QString());
        }
        // 不在这里清连接缓存：clearConnectionCache() 会销毁 QNAM 内部网络线程，
        // 中断此刻所有在途请求。ProxyFactory 按请求动态查询 Runtime，新请求
        // 自然走代理，无需（也不能）在这里清缓存。
    });
}

void NetworkStack::testCdnNodes(const QString &ipText,
                                std::function<void(QStringList, QStringList)> done)
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("CDN 节点测试入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (!done) {
        return;
    }

    // M-7：逐行解析——非法行只跳过该行并计入「已忽略」，不再整体失败。
    // 旧实现「任一行非法就整体失败」，界面只会显示「没有可测试的 IP」，
    // 既与刚才的「正在测试 N 个节点…」矛盾，也掩盖了真正原因。
    QStringList candidates;
    QStringList ignored;
    const QStringList lines = ipText.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        QString text = raw.trimmed();
        const int comment = text.indexOf('#');
        if (comment >= 0) {
            text = text.left(comment).trimmed();
        }
        if (text.isEmpty()) {
            continue;
        }
        QHostAddress address;
        if (!address.setAddress(text) || address.isNull() || address.isLoopback()
            || address.isMulticast() || address.isBroadcast()
            || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6) {
            ignored.append(text);
            continue;
        }
        const QString canonical = address.toString();
        if (!candidates.contains(canonical)) {
            candidates.append(canonical);
        }
    }
    if (candidates.isEmpty()) {
        if (!ignored.isEmpty()) {
            m_logBus.post(QStringLiteral("没有可测试的 IP：%1 行地址格式非法（%2）")
                              .arg(ignored.size()).arg(ignored.join(QStringLiteral("、"))));
        }
        done(QStringList(), ignored);
        return;
    }
    if (!ignored.isEmpty()) {
        m_logBus.post(QStringLiteral("已忽略 %1 行非法地址：%2")
                          .arg(ignored.size()).arg(ignored.join(QStringLiteral("、"))));
    }
    if (!m_cdnTestProber) {
        done(QStringList(), candidates);
        return;
    }

    m_cdnTestProber->start(candidates, [candidates, ignored, done](const QStringList &available) {
        QStringList rejected = ignored;
        for (const QString &address : candidates) {
            if (!available.contains(address)) {
                rejected.append(address);
            }
        }
        done(available, rejected);
    });
}

void NetworkStack::cancelCdnTests()
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("取消 CDN 测试入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (m_cdnTestProber) {
        m_cdnTestProber->cancel();
    }
}

void NetworkStack::resolveCdnAddresses(std::function<void(QStringList)> done,
                                        const net::CdnDnsQuery &query)
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("CDN DNS 解析入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (!m_cdnDns) {
        if (done) {
            done(QStringList());
        }
        return;
    }
    m_cdnDns->start(std::move(done), query);
}

void NetworkStack::cancelCdnDnsResolve()
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("取消 CDN DNS 解析入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (m_cdnDns) {
        m_cdnDns->cancel();
    }
}

void NetworkStack::resolveIpLocations(
    const QStringList &ips,
    std::function<void(const QMap<QString, QString> &)> done)
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("CDN IP 地理位置入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (!m_ipLocation) {
        if (done) {
            done(QMap<QString, QString>());
        }
        return;
    }
    m_ipLocation->start(ips, std::move(done));
}

void NetworkStack::cancelIpLocationResolve()
{
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("取消 CDN IP 地理位置入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (m_ipLocation) {
        m_ipLocation->cancel();
    }
}

void NetworkStack::wireDomainCollaboration()
{
    // PAY-M5：支付域识别到 isRelogin / 登录页 HTML 时，经此回调触发登录域
    // 统一收尾（清匿名快照、重建、引导重登）。三方同在网络线程，同步调用安全。
    m_pay->setSessionLostNotifier([this]() {
        if (m_login) {
            m_login->reportSessionLost();
        }
    });

    // 收敛：查票回包分析完成后，网络线程直接执行下单/候补/补查命令。
    // 命令载荷来自发起查询时冻结的输入，不再回 GUI 读选座快照。三方（查票、
    // 订单流、经停查询）都在网络线程，用 DirectConnection 同步执行；代次过滤
    // 已在 QueryTicket 回包入口完成，迟到命令不会到达这里。
    connect(m_query.get(), &IQueryService::flowCommandsReady, this,
            [this](const core::analysis::FlowCommands &commands) {
                if (!m_orderFlow) {
                    return;
                }
                const auto runCandidate = [&]() {
                    for (QChar code : commands.candidateSeatTypes) {
                        m_orderFlow->addCandidateSeatType(code);
                    }
                    if (commands.hasCandidateEntry) {
                        m_orderFlow->candidateEntry(commands.candidateEntry);
                    }
                };
                const auto runSubmit = [&]() {
                    if (commands.hasSubmit) {
                        m_orderFlow->submitFromQuery(
                            commands.submitDraft, commands.submitSeatType,
                            commands.submitSeats, commands.submitBedLow,
                            commands.submitBedMiddle, commands.submitBedHigh);
                    }
                    if (commands.hasMidStationRequery) {
                        restartMidStationQuery(
                            commands.midSelectedTrains, commands.midTrainNoMap,
                            commands.midSelectedSeatTypes, commands.midPassengerCount);
                    }
                };
                // 顺序与原来的 presenter 一致：候补优先时先候补，否则先选车。
                if (commands.candidateFirst) {
                    runCandidate();
                    runSubmit();
                } else {
                    runSubmit();
                    runCandidate();
                }
            },
            Qt::DirectConnection);

    // 登录成功 → 拉乘车人、取公网 IP、初始化余票接口。
    // 过去这三步写在 LoginClient::loginSuccess() 里，登录域因此认识查票域和支付域。
    connect(m_login.get(), &ILoginService::loginSucceeded, this, [this]() {
        m_query->getPassengerInfo();
        m_pay->warmPublicIp();
        m_query->leftTicketInit();
    });

    // 车站目录由支撑域下载并解析：查票域自己装码表，app 只拿同一份值装 completer。
    // 不再让界面解析原始正文后调 installStationDirectory 反向写回 net。
    connect(m_support.get(), &ISupportService::stationNamesReceived, this,
            [this](const StationDirectory &dir) {
                // L-22：shutdown() 之后事件循环若继续跑，排队回调仍会到达；
                // 此时查询服务可能已释放，先判活再使用。
                if (m_query == nullptr) {
                    return;
                }
                m_query->installStationDirectory(dir);
            },
            Qt::QueuedConnection);

    // 登录态失效 → 若有流程在跑就先按失败收尾。
    // 停抓票由 app 层监听 loginStateLost 自行做幂等停止；conf 重探由
    // LoginClient 自己按状态机决定是否进行，网络层不再重复驱动登录流程。
    connect(m_login.get(), &ILoginService::loginStateLost, this, [this]() {
        // M3：isBusy() 是订单/候补任一活动的逻辑或。额外检查 orderState()!=Idle
        // 会在「只有候补在跑」时漏掉 handleError()，候补流程滞留中间态。
        // handleError() 内部已对两条流程各自 failIfActive()，这里只判忙即可。
        if (m_orderFlow && m_orderFlow->isBusy()) {
            m_orderFlow->handleError();
        }
    });

    // R2-P0-01 兜底：logoutSucceeded 在网络侧原本没有任何停止入口，app 层的
    // teardownSession 只能在 GUI 线程经 executor 投递停流程；release 下若
    // GrabController 非 Grabbing 态，stopGrab() 不会顺带投递停止。这里在网络线程
    // 内补一条幂等停止（stopTicketFlows 本身幂等），确保注销后流程不滞留中间态。
    // 本 lambda 随 m_login（网络对象）在网络线程同步执行，守卫不会拒绝。
    connect(m_login.get(), &ILoginService::logoutSucceeded, this, [this]() {
        if (m_orderFlow) {
            m_orderFlow->stopTicketFlows();
        }
    });
}

void NetworkStack::restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                          const QMap<QString, QString> &trainNoMap,
                                          const QList<QString> &selectedSeatType,
                                          int passengerCount)
{
    // 网络线程入口：调用方（QueryPresenter）已经通过 NetworkExecutor::post()
    // 投递。这里不再自我转线程——那会让接口同时存在"可直接调"和"必须投递"
    // 两种理解。跨线程直接调用是编程错误，拒绝执行并留下可见日志。
    if (QThread::currentThread() != thread()) {
        m_logBus.post(QStringLiteral("经停查询入口被跨线程调用，已拒绝（应由 NetworkExecutor::post 投递）"));
        return;
    }
    if (!m_midTrain) {
        return;
    }
    MidStationSelection selection;
    selection.trains = selectedTrains;
    selection.trainNoMap = trainNoMap;
    selection.seatTypes = selectedSeatType;
    selection.passengerCount = passengerCount;
    // 配置、清上一轮、启动收进一次调用；调用方不再需要判断残留。
    m_midTrain->start(selection);
}

void NetworkStack::setQueryBaseUrlForTest(const QString &url)
{
    if (m_state) {
        m_state->setLeftTicketUrl(url);
    }
    // F26：测试用本地 fake server 不属于 12306 白名单；仅这个显式测试入口
    // 把该 host 加入 Session Cookie 白名单，生产路径完全不受影响。
    if (m_http) {
        const QString host = QUrl(url).host();
        m_http->setSessionCookieHostAllowed(
            [host](const QString &candidate) { return candidate.compare(host, Qt::CaseInsensitive) == 0; });
    }
}

void NetworkStack::setCdnProbeForTest(CdnProbeHook probe)
{
    m_cdnProber.reset(new cdn::Prober(&m_logBus, std::move(probe),
                                      cdn::kProbeTimeoutMs, this));
}

void NetworkStack::shutdown()
{
    // 销毁 QNetworkAccessManager / CookieJar / QTimer 必须在对象所属线程。
    // 与 restartMidStationQuery 保持同一套运行时校正：release 下 Q_ASSERT
    // 会被裁掉，不能靠"调用点恰好正确"。
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this]() { shutdown(); },
                                  Qt::BlockingQueuedConnection);
        return;
    }
    if (m_shutdown) {
        return;
    }
    m_shutdown = true;
    if (m_executor) {
        m_executor->markShutdown();
    }
    // 先作废探测并停本地代理子进程：迟到结果不能再拉起代理，
    // 后续请求必须走直连，不能再连到即将消失的端口。
    m_cdnGeneration.invalidate();
    if (m_cdnProber) {
        m_cdnProber->cancel();
    }
    if (m_cdnTestProber) {
        m_cdnTestProber->cancel();
    }
    if (m_cdnDns) {
        m_cdnDns->cancel();
    }
    if (m_ipLocation) {
        m_ipLocation->cancel();
    }
    if (m_cdnProxy) {
        m_cdnProxy->stop();
    }

    // 1) 先停外部驱动源：中转查询定时器与冻结表计时器
    //    （登录保活定时器现在归 LoginClient 自己）。
    if (m_midTrain) {
        m_midTrain->stop();
    }
    if (m_frozenTimer) {
        m_frozenTimer->stop();
    }

    // 2) 取消在途请求：之后的 finished 不会再回调协议对象。
    if (m_http) {
        m_http->abortAll();
    }
    // STUN 异步回调会打到 m_pay；先取消，确保回调不会在 PayClient 析构后触发。
    if (m_stun) {
        m_stun->abort();
    }

    // 3) 按「消费者 → 生产者」的顺序销毁协议对象。
    //    显式 reset 而不是依赖 QObject 父子析构：父子析构发生在传输层之后，
    //    lambda 捕获的 this 已经是悬空的。
    // R2-P2-05：OrderFlowService 持有 QueryTicket 引用（构造时注入 *m_query），
    // 是消费者；必须先于生产者 QueryTicket 析构，否则其析构/在途回调可能碰到
    // 已释放的 m_query。旧顺序 m_query 先 reset 违反"消费者→生产者"。
    m_orderFlow.reset();
    m_query.reset();
    m_login.reset();
    m_pay.reset();
    m_stun.reset();
    m_support.reset();

    // 4) 传输层与中间站查询最后销毁：它们的回调都捕获了上面的协议对象。
    m_midTrain.reset();
    m_http.reset();
    m_cdnProxy.reset();
    m_cdnProber.reset();
    m_cdnTestProber.reset();
    m_cdnDns.reset();
    m_ipLocation.reset();
    // SupportClient 的车站目录解析任务在全局线程池里捕获裸 LogBus*：
    // 关机前等它们全部结束，避免任务晚于 LogBus 析构再回调 post()。
    QThreadPool::globalInstance()->waitForDone();
    m_cdnRuntime.reset();
    m_tempFiles.reset();
    m_session.reset();
    m_state.reset();
    m_metrics.reset();
    // R2-P2-04：开头的 markShutdown() 已与跨线程 post 共享临界区并保证
    // 返回时没有 invokeMethod(this) 在途，此处 reset(executor) 销毁对象是安全的。
    m_executor.reset();
}

} // namespace net
