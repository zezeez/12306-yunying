#include "app/shell/appruntime.h"

#include "app/platform/secret_store.h"
#include "app/services/updaterollback.h"
#include "app/shell/cdnfacade.h"
#include "app/shell/networkfacade.h"
#include "app/shell/mainwindow.h"
#include "app/presentation/analysismessages.h"

#include "core/domain/literals.h"
#include "core/update/update_install.h"
#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/log/log_bus.h"

#include "net/transport/networkexecutor.h"
#include "net/common/protocolclient.h"
#include "net/networkstack.h"

#include "net/contracts/iqueryservice.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/isupportservice.h"

#include "version.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QMetaObject>
#include <QObject>
#include <QStringList>
#include <QThread>
#include <QTimer>

namespace app {

AppRuntime::AppRuntime(QApplication &app, core::LogBus &logBus,
                       core::ConfigService &configService)
    : m_app(app)
    , m_logBus(logBus)
    , m_configService(configService)
{
}

int AppRuntime::run()
{
    QApplication &a = m_app;
    core::LogBus &logBus = m_logBus;
    core::ConfigService &configService = m_configService;

    // 版本对账：版本指针（.yunying_current）记录"当前应当运行哪个版本"，
    // 上一次更新没走完时按待确认标记退回上一版本。
    const QString installRoot = core::update::installRootFrom(QCoreApplication::applicationDirPath());
    const QString currentVersionDir =
        QFileInfo(QCoreApplication::applicationDirPath()).fileName();
    const app::UpdateRollback::Outcome rollback =
        app::UpdateRollback::reconcileOnStartup(installRoot, currentVersionDir);
    if (rollback.rolledBack) {
        logBus.post(QObject::tr("上一次更新未完成，已回退到 %1").arg(rollback.restoredVersion));
    }

    // 秘密编解码必须先于配置装载；日志总线先建好，凭据异常才可见。
    app::SecretStore::install(&logBus);
    AppConfig::instance().publish();

    // 网络栈整体在工作线程内构造：QNAM、CookieJar、各项 QTimer 的线程亲和性
    // 都取构造线程，构造完再 moveToThread 会让它们留在界面线程。
    QThread netThread;
    netThread.setObjectName(QStringLiteral("net"));

    // 上下文对象属于网络线程，只充当 invokeMethod 的接收者；绝不在以自己为
    // 接收者的回调里 delete 自己。销毁交给 QThread::finished → deleteLater。
    QObject *netContext = new QObject;
    netContext->moveToThread(&netThread);
    QObject::connect(&netThread, &QThread::finished, netContext, &QObject::deleteLater);
    netThread.start();

    net::NetworkStack *stack = nullptr;
    net::PresentationMessages messages;
    messages.candidateMessages = [](const core::analysis::CandidateResult &result) {
        return app::candidateMessages(result);
    };
    // 配置的线程边界装配留在组合根：net 层只持有回调，不 include AppConfig。
    const auto configProvider = []() -> net::ProtocolClient::ConfigSnapshot {
        return AppConfig::instance().snapshot();  // 任意线程安全：读已发布快照
    };
    const auto beforePostHook = []() -> bool {
        if (!AppConfig::isGuiThread()) {
            return false;
        }
        AppConfig::instance().ensureFresh();      // 仅界面线程：按版本发布新快照
        return true;
    };
    QMetaObject::invokeMethod(
        netContext,
        [&stack, &logBus, messages, configProvider, beforePostHook]() {
            stack = new net::NetworkStack(logBus, messages, configProvider, beforePostHook);
        },
        Qt::BlockingQueuedConnection);

    // 共享存活令牌：网络栈销毁前置 false，所有门面与代理据此判活。
    auto alive = std::make_shared<std::atomic<bool>>(true);

    // 界面只拿到五个带存活令牌的域代理，不再持有任何网络域实现指针。
    app::NetworkFacade networkFacade(stack->executor(), stack->support(), stack->login(),
                                     stack->pay(), stack->query(), stack->frozenTrainService(),
                                     stack->saleTimeService(), stack->passengerService(),
                                     stack->orderFlowService(), alive);
    MainWindow *mainWindow = new MainWindow(stack->executor(), stack->metrics(), stack->logBus(),
                                            networkFacade.support(), networkFacade.login(),
                                            networkFacade.pay(), networkFacade.query(),
                                            networkFacade.orderFlow(),
                                            &AppConfig::instance().data(), configService,
                                            nullptr, networkFacade.frozenTrains(),
                                            networkFacade.saleTime(), networkFacade.passenger());
    mainWindow->setUp();
    // 升级重启等非 closeEvent 退出路径同样落盘窗口状态（幂等，正常关窗会写两次同值）。
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, mainWindow,
                     [mainWindow]() { mainWindow->saveUiState(); });

    // CDN 门面：八个操作统一收口。GUI 侧只拿到 weak_ptr，网络侧由存活令牌
    // 在投递前后各守一次——不再有任何 lambda 捕获裸 NetworkStack*。
    auto facade = std::make_shared<app::CdnFacade>(stack->executor(), stack, alive);
    const std::weak_ptr<app::CdnFacade> weakFacade = facade;

    mainWindow->setCdnConfigApplier(
        [weakFacade](bool enabled, int port, const QString &ipText,
                     std::function<void(net::CdnApplyResult)> done) {
            if (auto f = weakFacade.lock()) {
                f->applyCdn(enabled, port, ipText, std::move(done));
            }
        });
    mainWindow->setAnonymousQueryBootstrapApplier([weakFacade]() {
        if (auto f = weakFacade.lock()) { f->establishAnonymousQuery(); }
    });
    mainWindow->setCdnTester(
        [weakFacade](const QString &ipText,
                     std::function<void(QStringList, QStringList)> done) {
            if (auto f = weakFacade.lock()) { f->testCdn(ipText, std::move(done)); }
        });
    mainWindow->setCdnTestCanceller([weakFacade]() {
        if (auto f = weakFacade.lock()) { f->cancelCdnTest(); }
    });
    mainWindow->setCdnDnsResolver(
        [weakFacade](const net::CdnDnsQuery &query, std::function<void(QStringList)> done) {
            if (auto f = weakFacade.lock()) { f->resolveCdnDns(std::move(done), query); }
        });
    mainWindow->setCdnDnsCanceller([weakFacade]() {
        if (auto f = weakFacade.lock()) { f->cancelCdnDns(); }
    });
    mainWindow->setCdnIpLocationResolver(
        [weakFacade](const QStringList &ips,
                     std::function<void(const QMap<QString, QString> &)> done) {
            if (auto f = weakFacade.lock()) { f->resolveIpLocations(ips, std::move(done)); }
        });
    mainWindow->setCdnIpLocationCanceller([weakFacade]() {
        if (auto f = weakFacade.lock()) { f->cancelIpLocations(); }
    });

    // 按上次保存的配置恢复：关闭状态也走一次，确保运行时不残留旧代理。
    facade->applyCdn(configService.value(core::kCdnProxyEnabled, false).toBool(),
                     configService.value(core::kCdnProxyPort, 8899).toInt(),
                     configService.value(core::kCdnProxySelectedIp, QString()).toString());

    mainWindow->setWindowTitle(QObject::tr("云映 ") + QObject::tr(THISVERSION));
    mainWindow->setWindowIcon(QIcon(_(":/icon/images/ticket.ico")));

    // 窗口几何只由 MainWindow::restoreUiState() 处理（首次按 availableGeometry
    // 居中/最大化，恢复后只做屏幕内钳制）。组合根这里不再 move()，
    // 否则每次启动都会覆盖用户上次保存的位置。

    // 启动只按配置快照决定一次：开启匿名查询且快照为空时才发引导请求。
    // 登录重启后 captureAnonymousSession() 必然拒绝，必须显式引导。
    const bool anonymousQuery =
        configService.value(core::kQueryTicketAnonymousQuery, false).toBool();
    if (alive->load(std::memory_order_acquire)) {
        // 启动引导同样走门面代理：组合根不再向网络线程 lambda 捕获裸 NetworkStack*。
        if (anonymousQuery) {
            facade->establishAnonymousQuery();
        }
        networkFacade.login()->initLoginCookie();
        networkFacade.login()->getLoginConf();
        networkFacade.support()->checkUpdate();
        networkFacade.query()->leftTicketInit();
    }

    mainWindow->syncTime();
    mainWindow->show();

    // 两级 singleShot(0)：第一轮排在 show 事件之后，第二轮排在首帧 paint
    // 之后；任一早期崩溃都让待确认标记留在磁盘上，供下次启动回滚。
    QTimer::singleShot(0, mainWindow, [&a, installRoot, currentVersionDir]() {
        QTimer::singleShot(0, &a, [installRoot, currentVersionDir]() {
            app::UpdateRollback::markHealthy(installRoot, currentVersionDir);
        });
    });

    // 启动时不主动解析 CDN 节点：地域 DNS 解析改由用户在 CDN 设置页选定地域后触发。
    // 恢复首项的位置补查也按需触发：仅当 CDN 开关已开启时在首帧补查地理位置；
    // CDN 关闭时启动不发位置请求，等用户在设置页勾选开启后再补查。
    const bool cdnEnabledAtStartup =
        configService.value(core::kCdnProxyEnabled, false).toBool();
    if (cdnEnabledAtStartup) {
        QTimer::singleShot(0, mainWindow, [mainWindow]() {
            mainWindow->requestCdnNodeLocations();
        });
    }

    const int rc = a.exec();

    // 先收界面对象：组件的定时器与连接还引用着域接口指针。
    delete mainWindow;

    // 关停门面：令牌失效后，任何残留/迟到的 GUI 回调都不会再解引用网络对象。
    networkFacade.shutdown();
    facade->shutdown();

    // NetworkStack 拥有 QNAM / CookieJar / QTimer，必须在所属线程析构。
    // 用异步投递 + 任务末尾 quit 取代 BlockingQueuedConnection：后者没有超时，
    // 网络线程卡住时 GUI 会永久阻塞，后面有界的 wait() 根本执行不到。
    // netContext 在整个调用期间存活，回调返回后才随线程收尾释放。
    QMetaObject::invokeMethod(netContext, [stack]() {
        delete stack;
        QThread::currentThread()->quit();
    }, Qt::QueuedConnection);

    constexpr int kNetThreadWaitMs = 10000;
    if (!netThread.wait(kNetThreadWaitMs)) {
        // 超时后绝不能让仍在运行的 QThread 随作用域析构（Qt 会 abort/terminate，
        // 且日志"继续执行退出流程"与实际结果相反）。所有在途工作已由 shutdown()
        // 取消，这里只剩显式强制终止兜底，并同步等它真正结束。
        logBus.post(QObject::tr("网络线程在 %1 ms 内未退出，执行强制终止").arg(kNetThreadWaitMs));
        netThread.terminate();
        netThread.wait();
        logBus.post(QObject::tr("网络线程已强制终止，进程继续执行退出流程"));
    }

    // 配置最后一次落盘：先同步 drain 在途凭据任务，再整份提交。
    app::SecretStore::waitForPending(&logBus);
    AppConfig::instance().commitNow();
    // commitNow() 的整份提交会派生新的 protect/remove 任务，循环 drain 到无新任务。
    for (int round = 0; round < 3 && app::SecretStore::hasPendingTasks(); ++round) {
        app::SecretStore::waitForPending(&logBus);
    }
    // 停止并 join 懒加载的凭据工作线程，不再常驻到进程结束。
    app::SecretStore::shutdown();

    return rc;
}

} // namespace app
