#ifndef APP_SHELL_CDNFACADE_H
#define APP_SHELL_CDNFACADE_H

#include <QMap>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

#include "net/contracts/cdn_apply_result.h"
#include "net/contracts/cdn_dns_regions.h"

namespace net {
class ICdnOperations;
class NetworkExecutor;
}

namespace app {

// 存活令牌：GUI 注入的回调与网络线程任务共享同一份引用计数。
// 组合根在销毁 NetworkStack 之前置 false，此后任何投递/执行都在解引用
// 网络对象之前被挡住——门闩救不了"先解引用 stack 再 post"的写法，
// 这一层显式令牌才是 GUI 侧不再悬空的保证。
using CdnAliveToken = std::shared_ptr<std::atomic<bool>>;

// CDN 操作门面：八个原本散落在组合根里、各自捕获裸 NetworkStack* 的 lambda
// 收拢到这里。持有 executor 与窄接口指针，所有投递走同一个 postToNet()。
// 对象本身在 GUI 线程存活；注入给 MainWindow 的是 weak_ptr，窗口侧既不认识
// 网络栈，也不会因漏改顺序而留下悬空捕获。
class CdnFacade
{
public:
    CdnFacade(net::NetworkExecutor *executor, net::ICdnOperations *ops, CdnAliveToken alive);
    ~CdnFacade();

    CdnFacade(const CdnFacade &) = delete;
    CdnFacade &operator=(const CdnFacade &) = delete;

    // 置存活令牌为 false。必须在 GUI 线程调用，且早于 delete stack。
    void shutdown();

    // 与 MainWindow 的八个注入点一一对应。
    // M-7：done 在网络线程触发，报告配置应用的真实终态（Disabled/ParseError/
    // ProbeFailed/ProbePassed → Applied/StartFailed）；由调用方排回界面线程。
    void applyCdn(bool enabled, int port, const QString &ipText,
                  std::function<void(net::CdnApplyResult)> done = {});
    void establishAnonymousQuery();
    void testCdn(const QString &ipText, std::function<void(QStringList, QStringList)> done);
    void cancelCdnTest();
    void resolveCdnDns(std::function<void(QStringList)> done,
                       const net::CdnDnsQuery &query = {});
    void cancelCdnDns();
    void resolveIpLocations(const QStringList &ips,
                            std::function<void(const QMap<QString, QString> &)> done);
    void cancelIpLocations();

private:
    // 唯一的投递口：GUI 侧一律查令牌（关停后不接受新请求）；网络侧对普通
    // 命令也查一次，但取消类任务例外——它们由窗口析构在关停前排入队列，
    // 必须在 delete stack 之前执行，否则清不掉回调。
    void postToNet(std::function<void(net::ICdnOperations &)> fn,
                   bool allowDuringShutdown = false);

    net::NetworkExecutor *m_executor;
    net::ICdnOperations *m_ops;
    CdnAliveToken m_alive;
};

} // namespace app

#endif // APP_SHELL_CDNFACADE_H
