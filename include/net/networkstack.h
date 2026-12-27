#ifndef NET_NETWORKSTACK_H
#define NET_NETWORKSTACK_H

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

#include "core/flow/request_token.h"
#include "net/common/presentationmessages.h"
#include "net/common/protocolclient.h"
#include "core/domain/train_identify_key.h"
#include "net/contracts/icdnoperations.h"

class QTimer;
class QThread;

namespace core { class LogBus; }

class ILoginService;
class IOrderFlowService;
class IPayService;
class IQueryService;
class ISupportService;
class LoginClient;
class MidTrainQuery;
class NetMetrics;
class OrderFlowService;
class PayClient;
class QueryTicket;
class SessionData;
class SupportClient;

// 传输层与六个协议域客户端都在全局命名空间（它们只是以 net::EventClient /
// net::ProtocolClient 为基类），所以这两组前置声明必须分开放：放错命名空间
// 会让 unique_ptr 指向一个永远不完整的同名类型。
class HttpTransport;

namespace net {

class NetworkExecutor;
class QueryProtocolState;
class StunClient;
class TempFileRegistry;

namespace cdn {
class Controller;
class DnsResolver;
class IpLocationResolver;
class Prober;
class Runtime;
}

// 网络层组合根：把传输、事件、会话、协议状态与六个协议域按依赖顺序组装起来，
// 接好域间协作，并负责关停顺序。
//
// 这里取代了原来的 NetHelper：NetHelper 同时是组合根、线程调度器、会话/协议状态
// 持有者、域服务门面，四件事混在一个类里，任何一个域类都能顺着 `owner` 摸到其它
// 域的具体实现。现在：
//   - 只有本类认识具体实现，对外只给接口指针；
//   - 域类之间通过接口或注入的回调协作，不认识彼此；
//   - 网络线程的投递统一走 executor();
//   - 必须在本对象所属的线程（网络线程）里构造，也只能在该线程析构。
//     构造/析构线程约束由构造函数与析构函数里的运行时检查强制（release 也生效）：
//     这些 unique_ptr 持有的 QObject（QNAM/CookieJar/QTimer）在构造线程创建，
//     亲和性属于该线程；跨线程析构既是 Qt 未定义行为，也会让 shutdown() 的
//     BlockingQueuedConnection 在目标线程事件循环已停时死锁。
//     组合根（app/shell/appruntime.cpp）负责把 new 与 delete 都投递到网络线程。
class NetworkStack : public QObject, public net::ICdnOperations
{
    Q_OBJECT
public:
    // 配置快照提供者与投递前钩子都由组合根（app/main.cpp）构造并注入：
    // net 层只持有回调，不认识 AppConfig。configProvider 不是可选项——评审 7 后
    // configSnapshot() 在缺 provider / 空快照时 qFatal，不再静默回落默认配置；
    // 单测也必须显式注入（tst_net.cpp 的 testConfigProvider()）。
    using ConfigProvider = std::function<ProtocolClient::ConfigSnapshot()>;

    // messages 是展示层文案：由组合根（app/main.cpp）注入。
    // net 层只描述事实（选了哪趟车、哪个席别、余票多少），措辞在 app。
    explicit NetworkStack(core::LogBus &logBus, net::PresentationMessages messages = {},
                          ConfigProvider configProvider = {},
                          std::function<bool()> beforePostHook = {},
                          QObject *parent = nullptr);
    // 必须在所属线程（构造线程）析构；否则直接 abort（release 也生效）。
    // 先调 shutdown() 完成有序关停，再由 unique_ptr 按声明逆序析构成员。
    ~NetworkStack() override;

    NetworkStack(const NetworkStack &) = delete;
    NetworkStack &operator=(const NetworkStack &) = delete;

    // 界面 → 网络线程的命令投递入口（内部会先发布一份配置快照）。
    NetworkExecutor *executor() const { return m_executor.get(); }

    NetMetrics *metrics() const { return m_metrics.get(); }
    core::LogBus *logBus() const { return &m_logBus; }
    IOrderFlowService *orderFlowService() const;
    IQueryService *query() const;
    ILoginService *login() const;
    IPayService *pay() const;
    ISupportService *support() const;

    // CDN 配置入口：由界面经 executor() 投递到网络线程。协议层解析 IP 后
    // 先做 TLS 可用性探测（沿用历史 CDN 的握手 + 域名校验 + 3 秒超时），
    // 只把通过的 IP 交给本地 CONNECT 代理子进程；关闭时终止进程并恢复直连。
    // R1-B5.3：匿名查询开关开启时由组合根投递的一次性匿名引导（网络线程执行）。
    // 参数来自配置快照，方法内部再复核，关闭或已有快照时零请求。
    void establishAnonymousSession(bool anonymousQuery) override;

    // M-7：done 在网络线程触发，报告配置应用的真实终态；探测通过但代理尚未
    // 就绪时先报 ProbePassed，随后由 Controller 的状态观察者补报 Applied /
    // StartFailed。done 为空时保持旧「只写日志」行为（启动恢复路径）。
    void applyCdnConfig(bool enabled, int port, const QString &ipText,
                        std::function<void(const CdnApplyResult &)> done = {}) override;

    // 只探测不启用：设置页「测试节点」用。结果回调在调用线程触发，
    // 由组合根投递回界面线程显示，不改变正在运行的代理或连接缓存。
    void testCdnNodes(const QString &ipText,
                      std::function<void(QStringList, QStringList)> done) override;

    // A4/T1：取消在途的「测试节点」探测（只动测试 prober，不影响配置探测）。
    // 由组合根经 executor() 投递，窗口析构时先执行它清掉回调，避免窗口已删而
    // 网络线程仍持有指向窗口的 done。必须在网络线程调用。
    void cancelCdnTests() override;

    // 按 query 描述解析 kyfw.12306.cn 的地址记录（ECS UDP DNS 或 HTTPDNS 备选）；
    // 结果按值回调，由组合根投递回界面线程。由组合根经 executor() 投递，
    // 网络线程执行。
    void resolveCdnAddresses(std::function<void(QStringList)> done,
                             const net::CdnDnsQuery &query = {}) override;

    // 取消在途的 CDN DNS 解析（窗口析构时投递，先清回调再销毁网络栈）。
    void cancelCdnDnsResolve() override;

    // DNS 结果 / 测试通过节点的位置查询：按多接口回退链批量查询，结果按 IP 回调；
    // 必须在网络线程调用，done 也由本线程触发，由组合根投回界面线程。
    void resolveIpLocations(const QStringList &ips,
                            std::function<void(const QMap<QString, QString> &)> done) override;

    // 取消在途的位置查询（窗口析构与关停时投递）。
    void cancelIpLocationResolve() override;

    // 经停/中间站查询的重启入口：查票域只声明接口，实际执行者是 MidTrainQuery。
    void restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                const QMap<QString, QString> &trainNoMap,
                                const QList<QString> &selectedSeatType,
                                int passengerCount);

    // 单测专用：把余票查询基准 URL 指向本地假 HTTP 服务，用可控时序驱动
    // claim/cancel 交错。生产路径不调用，仅由 tst_net 的竞态用例使用。
    void setQueryBaseUrlForTest(const QString &url);

    // 单测专用：把配置探测换成可控假探测，验证同配置失败重试不被缓存短路。
    using CdnProbeHook = std::function<void(const QString &, int,
                                            const std::function<void(bool)> &)>;
    void setCdnProbeForTest(CdnProbeHook probe);

    // 幂等：停定时器 → 取消在途请求 → 按「消费者 → 生产者」顺序销毁协议对象 →
    // 最后销毁传输层与中间站查询。顺序有测试守着（tests/net/net/tst_net.cpp）。
    void shutdown();

private:
    void wireDomainCollaboration();

    // M-7：把一次 CDN 配置应用的真实终态交给 done（代次校验后取走并清空，
    // 保证终态恰好回传一次）。serial 来自 m_cdnApplyToken。
    void finishCdnApply(std::uint64_t serial, CdnApplyResult::Status status,
                        const QStringList &addresses, const QString &detail);
    // Controller 生命周期观察者（M-7）：READY → Applied，失败 → StartFailed。
    void onCdnProxyStateChanged(bool ready, const QString &detail);

    core::LogBus &m_logBus;
    net::PresentationMessages m_messages;
    std::unique_ptr<NetworkExecutor> m_executor;
    std::unique_ptr<NetMetrics> m_metrics;
    std::unique_ptr<QueryProtocolState> m_state;
    // 冻结车次的 1Hz 推进器：定时器属于 net 层，core 的 FrozenTrain 只是纯值表。
    std::unique_ptr<QTimer> m_frozenTimer;
    std::unique_ptr<SessionData> m_session;
    std::unique_ptr<TempFileRegistry> m_tempFiles;
    std::unique_ptr<cdn::Runtime> m_cdnRuntime;
    std::unique_ptr<cdn::Prober> m_cdnProber;
    std::unique_ptr<cdn::Prober> m_cdnTestProber;
    std::unique_ptr<cdn::DnsResolver> m_cdnDns;
    std::unique_ptr<cdn::IpLocationResolver> m_ipLocation;
    std::unique_ptr<cdn::Controller> m_cdnProxy;
    core::flow::RoundToken m_cdnGeneration;
    // #9 / M-05：上一轮探测通过且已提交给代理的归一化 CDN 配置。
    // 只有相同配置且代理确实生效时才短路；探测失败/助手退出后绝不缓存请求配置。
    bool m_cdnConfigInitialized = false;
    bool m_cdnConfigEnabled = false;
    quint16 m_cdnConfigPort = 0;
    QStringList m_cdnConfigAddresses;
    // M-3：启用探测在途标记。禁用请求不得因「缓存里本来就是禁用态」而短路，
    // 否则在途探测不会被取消，探测通过后会把代理静默启动起来。
    bool m_cdnProbePending = false;
    // M-7：配置应用结果回传。m_cdnApplyToken 作废旧应用轮次；done 恰好消费一次。
    // m_cdnProxyWaitSerial 非 0 表示本轮已报 ProbePassed、还在等代理 READY/失败
    // 的异步终态（只在探测通过提交 Controller 后置位）。
    std::function<void(const CdnApplyResult &)> m_cdnApplyDone;
    core::flow::RoundToken m_cdnApplyToken;
    std::uint64_t m_cdnProxyWaitSerial = 0;
    std::unique_ptr<HttpTransport> m_http;
    // STUN 查询器由 m_pay 持有引用；声明在 m_pay 之前保证先构造、后析构。
    std::unique_ptr<StunClient> m_stun;
    std::unique_ptr<QueryTicket> m_query;
    std::unique_ptr<SupportClient> m_support;
    std::unique_ptr<PayClient> m_pay;
    std::unique_ptr<LoginClient> m_login;
    std::unique_ptr<OrderFlowService> m_orderFlow;
    std::unique_ptr<MidTrainQuery> m_midTrain;
    bool m_shutdown = false;
};

} // namespace net

#endif // NET_NETWORKSTACK_H
