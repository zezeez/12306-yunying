#include "app/shell/appruntime.h"

#include "app/platform/secret_store.h"
#include "app/services/updaterollback.h"
#include "app/shell/cdnfacade.h"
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
#include <QScreen>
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

    MainWindow *mainWindow = new MainWindow(stack->executor(), stack->metrics(), stack->logBus(),
                                            stack->support(), stack->login(), stack->pay(),
                                            stack->query(), stack->orderFlowService(),
                                            &AppConfig::instance().data(), configService);
    mainWindow->setUp();

    // CDN 门面：八个操作统一收口。GUI 侧只拿到 weak_ptr，网络侧由存活令牌
    // 在投递前后各守一次——不再有任何 lambda 捕获裸 NetworkStack*。
    auto alive = std::make_shared<std::atomic<bool>>(true);
    auto facade = std::make_shared<app::CdnFacade>(stack->executor(), stack, alive);
    const std::weak_ptr<app::CdnFacade> weakFacade = facade;

    mainWindow->setCdnConfigApplier(
        [weakFacade](bool enabled, int port, const QString &ipText) {
            if (auto f = weakFacade.lock()) { f->applyCdn(enabled, port, ipText); }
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
        [weakFacade](std::function<void(QStringList)> done) {
            if (auto f = weakFacade.lock()) { f->resolveCdnDns(std::move(done)); }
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

    const QList<QScreen *> screen = QGuiApplication::screens();
    if (!screen.isEmpty()) {
        const QRect rect = screen[0]->geometry();
        mainWindow->move((rect.width() - mainWindow->width()) / 2,
                         (rect.height() - mainWindow->height()) / 2);
    }

    // 启动只按配置快照决定一次：开启匿名查询且快照为空时才发引导请求。
    // 登录重启后 captureAnonymousSession() 必然拒绝，必须显式引导。
    const bool anonymousQuery =
        configService.value(core::kQueryTicketAnonymousQuery, false).toBool();
    net::NetworkExecutor *executor = stack->executor();
    net::NetworkStack *stackForStartup = stack;
    if (alive->load(std::memory_order_acquire)) {
        executor->post([alive, stackForStartup, anonymousQuery]() {
            if (!alive->load(std::memory_order_acquire)) {
                return;
            }
            net::NetworkStack &s = *stackForStartup;
            if (anonymousQuery) {
                s.establishAnonymousSession(true);
            }
            s.login()->initLoginCookie();
            s.login()->getLoginConf();
            s.support()->checkUpdate();
            s.query()->leftTicketInit();
        });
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

    // CDN 启动时若配置为开启，首帧后解析一次 kyfw.12306.cn 的地址记录。
    if (configService.value(core::kCdnProxyEnabled, false).toBool()) {
        QTimer::singleShot(0, mainWindow, [mainWindow]() {
            mainWindow->requestCdnDnsResolve();
        });
    }
    // 恢复首项在 build 阶段只 addItem 了纯 IP，首帧后统一补查地理位置。
    QTimer::singleShot(0, mainWindow, [mainWindow]() {
        mainWindow->requestCdnNodeLocations();
    });

    const int rc = a.exec();

    // 先收界面对象：组件的定时器与连接还引用着域接口指针。
    delete mainWindow;

    // 关停门面：令牌失效后，任何残留/迟到的 GUI 回调都不会再解引用网络对象。
    facade->shutdown();

    // NetworkStack 拥有 QNAM / CookieJar / QTimer，必须在所属线程析构。
    // netContext 在整个调用期间存活，回调返回后才随线程收尾释放。
    QMetaObject::invokeMethod(netContext, [stack]() { delete stack; }, Qt::BlockingQueuedConnection);

    netThread.quit();
    constexpr int kNetThreadWaitMs = 10000;
    if (!netThread.wait(kNetThreadWaitMs)) {
        logBus.post(QObject::tr("网络线程在 %1 ms 内未退出，进程继续执行退出流程")
                        .arg(kNetThreadWaitMs));
    }

    // 配置最后一次落盘：先同步 drain 在途凭据任务，再整份提交。
    app::SecretStore::waitForPending(&logBus);
    AppConfig::instance().commitNow();
    // commitNow() 的整份提交会派生新的 protect/remove 任务，循环 drain 到无新任务。
    for (int round = 0; round < 3 && app::SecretStore::hasPendingTasks(); ++round) {
        app::SecretStore::waitForPending(&logBus);
    }

    return rc;
}

} // namespace app
