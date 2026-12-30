#ifndef APP_CONTROLLERS_CDNSETTINGSCONTROLLER_H
#define APP_CONTROLLERS_CDNSETTINGSCONTROLLER_H

#include <QMap>
#include <QObject>
#include <QStringList>

#include "core/flow/request_token.h"
#include "net/contracts/cdn_apply_result.h"
#include "net/contracts/cdn_dns_regions.h"

#include <functional>
#include <atomic>
#include <memory>

namespace core { class ConfigService; }

namespace app {

// CDN 设置编排（评审 11）：把散在 MainWindow 里的三段连接、三个回调注入、
// 跨线程存活令牌判活与 invokeMethod 排队，全部收进本控制器。
//
// 它不认识任何 QWidget：探测结果通过 testFinished 信号发出，由窗口转发给
// 设置对话框（Qt 连接会在对话框析构时自动断开，因此不会悬空）。读配置与
// 三件网络侧动作都由组合根注入的窄回调完成，控制器只负责编排与生命周期。
class CdnSettingsController : public QObject
{
    Q_OBJECT

public:
    // M-7：applier 携带结果回调，done 在网络线程触发；控制器负责用存活令牌
    // 判活、按应用代次校验后把终态排回界面线程发出 cdnApplyFinished。
    using ConfigApplier = std::function<void(bool, int, QString,
        std::function<void(net::CdnApplyResult)>)>;
    using Tester = std::function<void(QString, std::function<void(QStringList, QStringList)>)>;
    using TestCanceller = std::function<void()>;
    // DNS 解析：把回调投递到网络线程执行，回调在网络线程触发。
    // query 描述 ECS 代表网段与服务器，或 HTTPDNS 代表客户端 IP，由 cdnDnsQueryForRegion 换算。
    using DnsResolver = std::function<void(const net::CdnDnsQuery &,
                                           std::function<void(QStringList)>)>;
    using DnsCanceller = std::function<void()>;
    // IP 地理位置批量查询：同样投递到网络线程，结果按 IP 索引。
    using IpLocationResolver = std::function<void(
        const QStringList &, std::function<void(const QMap<QString, QString> &)>)>;
    using IpLocationCanceller = std::function<void()>;

    explicit CdnSettingsController(core::ConfigService *config, QObject *parent = nullptr);
    ~CdnSettingsController() override;

    void setConfigApplier(ConfigApplier applier);
    void setTester(Tester tester);
    void setTestCanceller(TestCanceller canceller);
    void setDnsResolver(DnsResolver resolver);
    void setDnsCanceller(DnsCanceller canceller);
    void setIpLocationResolver(IpLocationResolver resolver);
    void setIpLocationCanceller(IpLocationCanceller canceller);

public slots:
    // 配置变更意图：读当前配置三键，交给 applier 投递到网络线程。
    void applyConfig();
    // 测试节点：只探测、不重启代理，结果排回本线程后经信号发出。
    void testNodes(const QString &ipText);
    // 取消在途探测（析构时也会调用）。
    void cancelTest();
    // 请求 DNS 解析 kyfw.12306.cn 的地址记录（默认 A，编译开启时含 AAAA；
    // 启动完成 / CDN 从关到开时调用）。
    void requestDnsAddresses();
    // 取消在途 DNS 解析（析构时也会调用）。
    void cancelDns();
    // 为一批 IP（DNS 结果 / 测试通过节点）查询地理位置，结果按 IP 更新下拉框。
    void requestIpLocations(const QStringList &ips);

signals:
    // 探测结束，已在界面线程；窗口把它转发给设置对话框。
    void testFinished(const QStringList &available, const QStringList &rejected);
    // DNS 解析结束，已在界面线程；窗口把它转发给设置对话框追加到下拉框。
    void dnsAddressesReady(const QStringList &addresses);
    // M-11/M-12：在途 DNS 被取消，窗口据此结束设置页的「正在获取…」文案。
    void dnsCancelled();
    // 地理位置查询结束，已在界面线程；窗口转发给设置对话框更新对应条目。
    void ipLocationReady(const QMap<QString, QString> &locations);
    // M-7：CDN 配置应用的真实终态，已在界面线程；窗口转发给设置对话框。
    void cdnApplyFinished(const net::CdnApplyResult &result);

private:
    // 不发光信号的内部清理：析构期调用，避免重入已部分析构的界面槽。
    void cancelDnsWithoutSignal();
    core::ConfigService *m_config = nullptr;
    ConfigApplier m_configApplier;
    Tester m_tester;
    TestCanceller m_testCanceller;
    DnsResolver m_dnsResolver;
    DnsCanceller m_dnsCanceller;
    IpLocationResolver m_ipLocationResolver;
    IpLocationCanceller m_ipLocationCanceller;
    // R2-P3-03：测试代次。连续点"测试节点"时旧探测的迟到回包不得覆盖新一轮结果。
    core::flow::RoundToken m_test;
    // DNS 代次：启动解析与手动开启可能并发，旧回包不得覆盖新一轮。
    core::flow::RoundToken m_dns;
    // 地理位置代次：DNS 与测试通过都可能发查询，旧回包不得覆盖新条目。
    core::flow::RoundToken m_location;
    // M-7：应用代次。连续点「应用节点」/开关/改端口时旧应用的迟到终态不得覆盖
    // 新一轮结果；析构时一并作废。
    core::flow::RoundToken m_apply;
    // 跨线程存活令牌：网络线程回包把结果排回界面线程 emit 前，用它判活。
    // 用 std::shared_ptr<std::atomic<bool>> 而非 QPointer——QPointer 指向 GUI 线程
    // 对象却在网络线程拷贝/析构其副本，会与 GUI 线程的析构争用 QObject guard 链表。
    // shared_ptr 副本的引用计数是原子操作、跨线程安全；析构首行 store(false)，
    // 而判活 + emit 都在界面线程执行，与本对象析构天然串行，不存在判活后又被析构的窗口。
    std::shared_ptr<std::atomic<bool>> m_alive = std::make_shared<std::atomic<bool>>(true);
};

} // namespace app

#endif // APP_CONTROLLERS_CDNSETTINGSCONTROLLER_H
