#include "app/shell/cdnfacade.h"

#include "net/contracts/icdnoperations.h"
#include "net/transport/networkexecutor.h"

#include <utility>

namespace app {

CdnFacade::CdnFacade(net::NetworkExecutor *executor, net::ICdnOperations *ops,
                     CdnAliveToken alive)
    : m_executor(executor)
    , m_ops(ops)
    , m_alive(std::move(alive))
{
}

CdnFacade::~CdnFacade() = default;

void CdnFacade::shutdown()
{
    m_alive->store(false, std::memory_order_release);
}

void CdnFacade::postToNet(std::function<void(net::ICdnOperations &)> fn,
                          bool allowDuringShutdown)
{
    // GUI 侧：令牌失效后连 executor 都不再访问，更不会解引用网络对象。
    if (!m_alive->load(std::memory_order_acquire)) {
        return;
    }
    net::ICdnOperations *ops = m_ops;
    m_executor->post([alive = m_alive, ops, fn = std::move(fn), allowDuringShutdown]() {
        // 网络侧：普通命令在排队期间可能已经关停，执行前再查一次。取消类
        // 任务是窗口析构时排队的，必须在 delete stack 之前照常执行。
        if (!allowDuringShutdown && !alive->load(std::memory_order_acquire)) {
            return;
        }
        fn(*ops);
    });
}

void CdnFacade::applyCdn(bool enabled, int port, const QString &ipText,
                         std::function<void(net::CdnApplyResult)> done)
{
    postToNet([enabled, port, ipText, done = std::move(done)](net::ICdnOperations &ops) {
        ops.applyCdnConfig(enabled, port, ipText, done);
    });
}

void CdnFacade::establishAnonymousQuery()
{
    postToNet([](net::ICdnOperations &ops) { ops.establishAnonymousSession(true); });
}

void CdnFacade::testCdn(const QString &ipText,
                        std::function<void(QStringList, QStringList)> done)
{
    postToNet([ipText, done = std::move(done)](net::ICdnOperations &ops) {
        ops.testCdnNodes(ipText, done);
    });
}

void CdnFacade::cancelCdnTest()
{
    postToNet([](net::ICdnOperations &ops) { ops.cancelCdnTests(); },
              /*allowDuringShutdown=*/true);
}

void CdnFacade::resolveCdnDns(std::function<void(QStringList)> done,
                              const net::CdnDnsQuery &query)
{
    postToNet([done = std::move(done), query](net::ICdnOperations &ops) {
        ops.resolveCdnAddresses(done, query);
    });
}

void CdnFacade::cancelCdnDns()
{
    postToNet([](net::ICdnOperations &ops) { ops.cancelCdnDnsResolve(); },
              /*allowDuringShutdown=*/true);
}

void CdnFacade::resolveIpLocations(
    const QStringList &ips, std::function<void(const QMap<QString, QString> &)> done)
{
    postToNet([ips, done = std::move(done)](net::ICdnOperations &ops) {
        ops.resolveIpLocations(ips, done);
    });
}

void CdnFacade::cancelIpLocations()
{
    postToNet([](net::ICdnOperations &ops) { ops.cancelIpLocationResolve(); },
              /*allowDuringShutdown=*/true);
}

} // namespace app
