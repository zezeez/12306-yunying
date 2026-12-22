#include "app/platform/secret_store.h"
#include "app/services/updaterollback.h"
#include "app/shell/mainwindow.h"
#include "app/presentation/analysismessages.h"

#include "core/domain/literals.h"
#include "core/update/update_install.h"

#include <QApplication>
#include <QStringList>
#include <functional>
#include <QFont>
#include <QObject>
#include <QThread>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStandardPaths>
#include <QTextStream>
#include <QDateTime>
#include <QSplashScreen>
#include <QScreen>
#include <QTimer>
#include <QTimeZone>

#include "app/platform/sysutil.h"

#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/session/sessiondata.h"

#include "core/log/log_bus.h"

#include "net/transport/networkexecutor.h"
#include "net/common/protocolclient.h"
#include "net/networkstack.h"

#include "net/contracts/iqueryservice.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/isupportservice.h"

#include "version.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    // 全局字体：优先 Windows 常见中文字体，缺失时回落到 Qt 默认。
    // 控件只调整字重与字号，不再各自写死“宋体 9pt”。
    QFont appFont;
    appFont.setFamilies({QStringLiteral("Microsoft YaHei UI"),
                         QStringLiteral("Microsoft YaHei"),
                         QStringLiteral("PingFang SC"),
                         QStringLiteral("Noto Sans CJK SC")});
    appFont.setPointSize(10);
    a.setFont(appFont);

    // 跨线程投递乘车人快照需要元类型支持。

    QFile qss(QStringLiteral(":/res/main.qss"));
    if (qss.open(QFile::ReadOnly)) {
        a.setStyleSheet(qss.readAll());
        qss.close();
    }

    QCoreApplication::setOrganizationName(_("yuny"));
    QCoreApplication::setOrganizationDomain(_("op9.top"));
    QCoreApplication::setApplicationName(_("云映"));

    // 日志总线在界面线程创建：网络线程只往里投递文本，界面直接读，
    // 任何一侧析构它都不会发生在“别人的线程”里。
    core::LogBus logBus;

    // 版本对账：版本指针（.yunying_current）记录"当前应当运行哪个版本"，
    // 指针只有被读才有意义——这里就是它的消费方。
    // 上一次更新如果没走完（新版本起不来），待确认标记还在，启动时按它退回
    // 上一版本；上一版本的目录一直没被删，随时能用。
    const QString installRoot = core::update::installRootFrom(QCoreApplication::applicationDirPath());
    const QString currentVersionDir =
        QFileInfo(QCoreApplication::applicationDirPath()).fileName();
    const app::UpdateRollback::Outcome rollback =
        app::UpdateRollback::reconcileOnStartup(installRoot, currentVersionDir);
    if (rollback.rolledBack) {
        logBus.post(QObject::tr("上一次更新未完成，已回退到 %1").arg(rollback.restoredVersion));
    }

    // 配置在界面线程构造并发布首份快照：网络线程只读快照，
    // 避免 AppConfig 的首次构造与读盘发生在网络线程。
    // 秘密编解码必须先于配置装载安装好：ConfigData::loadFromStore() 要用它把
    // 邮箱授权码等密文解成明文（core 只认接口，具体实现在 app 层）。
    // 日志总线要先建好：凭据存不下或解不开时，原因要写进界面可见的日志。
    app::SecretStore::install(&logBus);
    AppConfig::instance().publish();
    // 全界面共享一个配置门面：视图只做控件与 DTO 的绑定，规则在 core。
    core::ConfigService configService;

    // 网络栈整体在工作线程内构造：QNetworkAccessManager、CookieJar、各项 QTimer
    // 的线程亲和性都取构造线程，构造完再 moveToThread 会让它们留在界面线程。
    QThread netThread;
    netThread.setObjectName(QStringLiteral("net"));

    // 上下文对象同样属于网络线程，但它只充当 invokeMethod 的接收者，
    // 绝不能作为"以自己为接收者的回调里 delete 自己"的目标：invokeMethod 在
    // 回调返回后仍要访问接收者，Qt 明确不推荐这种 delete-this 模式。
    // 销毁交给 QThread::finished：该信号在事件循环停止后从本线程发出，
    // Qt 在线程收尾阶段仍会处理 DeferredDelete，于是对象在所属线程、
    // 且一定在停线程之后才释放。
    QObject *netContext = new QObject;
    netContext->moveToThread(&netThread);
    QObject::connect(&netThread, &QThread::finished, netContext, &QObject::deleteLater);
    netThread.start();

    net::NetworkStack *stack = nullptr;
    // 展示层文案在这一层接上：net 只产出事实（选了哪趟车、哪个席别、余票多少），
    // 句子与 HTML 标记由 app 的 analysismessages 拼。
    net::PresentationMessages messages;
    messages.candidateMessages = [](const core::analysis::CandidateResult &result) {
        return app::candidateMessages(result);
    };
    // 配置的线程边界装配留在组合根：net 层只持有回调，不再 include/触达 AppConfig。
    // 投递前钩子在调用方线程执行，非 GUI 投递直接返回 false，由 NetworkExecutor
    // 记一条可诊断的日志（任务照常执行，但调用方知道快照可能过期）。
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

    // 界面只拿「投递命令 + 指标快照 + 日志总线 + 五个域接口」，不再有一个能构造整个
    // 网络栈的门面对象；组合根（NetworkStack）只存在于网络线程里。
    MainWindow *mainWindow = new MainWindow(stack->executor(), stack->metrics(), stack->logBus(),
                                            stack->support(), stack->login(), stack->pay(),
                                            stack->query(), stack->orderFlowService(),
                                            &AppConfig::instance().data(), configService);
    mainWindow->setUp();

    // CDN 配置从界面经 executor 投递到网络线程；界面只认识这一个函数。
    const auto applyCdn = [stack](bool enabled, int port, const QString &ipText) {
        stack->executor()->post([stack, enabled, port, ipText]() {
            stack->applyCdnConfig(enabled, port, ipText);
        });
    };
    mainWindow->setCdnConfigApplier(applyCdn);

    // R1-B5.3：设置页把「匿名查询从关切到开」的意图交给组合根，这里投递一次
    // 匿名引导。NetworkAdapter 的 Session 路径永远失败关闭，不自行发请求。
    const auto establishAnonymousQuery = [stack]() {
        stack->executor()->post([stack]() { stack->establishAnonymousSession(true); });
    };
    mainWindow->setAnonymousQueryBootstrapApplier(establishAnonymousQuery);

    // 「测试节点」只跑探测、不重启代理；结果回调由 MainWindow 排回界面线程。
    const auto testCdn = [stack](const QString &ipText,
                                 std::function<void(QStringList, QStringList)> done) {
        stack->executor()->post([stack, ipText, done]() {
            stack->testCdnNodes(ipText, done);
        });
    };
    mainWindow->setCdnTester(testCdn);

    // A4/T1：窗口析构时经 executor 投递取消在途探测。它与随后的 delete stack
    // 在同一网络线程按 FIFO 执行，先取消回调、再销毁网络栈。
    const auto cancelCdnTest = [stack]() {
        stack->executor()->post([stack]() { stack->cancelCdnTests(); });
    };
    mainWindow->setCdnTestCanceller(cancelCdnTest);

    // CDN DNS 解析（kyfw.12306.cn 的地址记录）：投递到网络线程，结果回调在网络线程
    // 触发后由 CdnSettingsController 排回界面线程追加到可选节点下拉框。
    const auto resolveCdnDns = [stack](std::function<void(QStringList)> done) {
        stack->executor()->post([stack, done]() {
            stack->resolveCdnAddresses(done);
        });
    };
    mainWindow->setCdnDnsResolver(resolveCdnDns);
    const auto cancelCdnDns = [stack]() {
        stack->executor()->post([stack]() { stack->cancelCdnDnsResolve(); });
    };
    mainWindow->setCdnDnsCanceller(cancelCdnDns);

    // 下拉框新增 IP（DNS 解析 / 测试通过）的地理位置查询：同样投递到网络线程；
    // api.db-ip.com 不在 CDN 代理白名单里，查询本身走直连。
    const auto resolveIpLocations = [stack](
        const QStringList &ips,
        std::function<void(const QMap<QString, QString> &)> done) {
        stack->executor()->post([stack, ips, done]() {
            stack->resolveIpLocations(ips, done);
        });
    };
    mainWindow->setCdnIpLocationResolver(resolveIpLocations);
    const auto cancelIpLocations = [stack]() {
        stack->executor()->post([stack]() { stack->cancelIpLocationResolve(); });
    };
    mainWindow->setCdnIpLocationCanceller(cancelIpLocations);

    // 按上次保存的配置恢复：关闭状态也会走一次，确保运行时不残留旧代理。
    applyCdn(configService.value(core::kCdnProxyEnabled, false).toBool(),
             configService.value(core::kCdnProxyPort, 8899).toInt(),
             configService.value(core::kCdnProxySelectedIp, QString()).toString());

    mainWindow->setWindowTitle(QObject::tr("云映 ") + QObject::tr(THISVERSION));
    mainWindow->setWindowIcon(QIcon(_(":/icon/images/ticket.ico")));

    QList<QScreen *> screen = QGuiApplication::screens();
    if (!screen.isEmpty()) {
        QRect rect = screen[0]->geometry();
        mainWindow->move((rect.width() - mainWindow->width()) / 2, (rect.height() - mainWindow->height()) / 2);
    }

    // 启动只按配置快照决定一次：开启匿名查询且快照为空时才发引导请求。
    // 记住登录重启后 captureAnonymousSession() 必然拒绝，必须显式引导。
    const bool anonymousQuery =
        configService.value(core::kQueryTicketAnonymousQuery, false).toBool();
    stack->executor()->post([stack, anonymousQuery]() {
        if (anonymousQuery) {
            stack->establishAnonymousSession(true);
        }
        stack->login()->initLoginCookie();
        stack->login()->getLoginConf();
        stack->support()->checkUpdate();
        stack->query()->leftTicketInit();
    });

    mainWindow->syncTime();
    mainWindow->show();

    // 走到"确认可用"：本次更新到此才算真的走完。
    // 在这之前崩溃，下次启动会按待确认标记回滚——所以这个标记必须等到
    // 事件循环真正跑起来、首帧渲染之后再清。
    // F15：旧实现在 show() 后、exec() 前就 markHealthy，主窗口首帧初始化
    // 崩溃时还没进事件循环就已被认定健康，回滚标记被过早清掉。
    // 两级 singleShot(0)：第一轮排在 show 事件之后，第二轮再排在首帧 paint
    // 之后。只在事件循环真正转过两圈、窗口已经画出来后才确认健康；
    // 任一早期崩溃都让 pending 标记留在磁盘上，供下次启动回滚。
    QTimer::singleShot(0, mainWindow, [&a, installRoot, currentVersionDir]() {
        QTimer::singleShot(0, &a, [installRoot, currentVersionDir]() {
            app::UpdateRollback::markHealthy(installRoot, currentVersionDir);
        });
    });

    // CDN 启动时若配置为开启，启动完成后解析一次 kyfw.12306.cn 的地址记录，
    // 把节点补进设置页下拉框（只填入显示，不自动重启代理）。
    // 排在首帧之后，避免与启动握手抢占网络线程；由窗口在 GUI 线程触发，
    // controller 内部再经 executor 投递到网络线程。
    if (configService.value(core::kCdnProxyEnabled, false).toBool()) {
        QTimer::singleShot(0, mainWindow, [mainWindow]() {
            mainWindow->requestCdnDnsResolve();
        });
    }

    // 从 kCdnProxySelectedIp 恢复的首项在 build() 阶段只 addItem 了纯 IP，
    // 当时 MainWindow 尚未连接位置转发信号，无法补查。首帧之后统一为所有
    // 未带位置的条目（含该首项）补查一次地理位置；CDN 关闭时该项仍在框里，
    // 因此无条件触发。后续 DNS/测试回包会再查一次全部待定位项，代次作废
    // 旧查询，但每次都覆盖全部，不会漏项。
    QTimer::singleShot(0, mainWindow, [mainWindow]() {
        mainWindow->requestCdnNodeLocations();
    });

    const int rc = a.exec();

    // 先收界面对象：组件的定时器与连接还引用着域接口指针，等网络栈删掉再析构
    // 它们就会留下悬空指针（进程反正要退出，但“靠退出掩盖”不该是设计）。
    delete mainWindow;

    // NetworkStack 拥有 QNetworkAccessManager / CookieJar / QTimer，必须在它的
    // 所属线程里析构。接收者 netContext 在整个调用期间存活，回调返回后才随
    // 线程收尾释放——删的是另一个对象，不是接收者自己。
    // F33：这里是可审计的唯一删除点。GUI 侧捕获的 stack 只是域接口视图，
    // 所有投递都在 delete mainWindow 之前排入 executor；删除后不再有新投递。
    QMetaObject::invokeMethod(netContext, [stack]() { delete stack; }, Qt::BlockingQueuedConnection);

    // 统一顺序：先停事件循环、等线程结束；上下文对象由 finished → deleteLater
    // 在该线程的收尾阶段自行释放。主线程不再 delete 任何属于网络线程的对象。
    netThread.quit();
    // #10：有界等待网络线程收尾，避免任何残留阻塞（如 CDN 子进程回收）把整个
    // 进程退出无限期挂住；超时输出诊断后继续退出，不再无期限等待。
    constexpr int kNetThreadWaitMs = 10000;
    if (!netThread.wait(kNetThreadWaitMs)) {
        logBus.post(QObject::tr("网络线程在 %1 ms 内未退出，进程继续执行退出流程")
                        .arg(kNetThreadWaitMs));
    }

    // 配置最后一次落盘：先同步 drain 在途凭据任务（a.exec() 已停，不能再靠
    // 事件循环释放 busyMutex），再整份提交，保证"界面点过的每一项"都等于磁盘上的值。
    // F25：两步不是冗余——waitForPending 只归还 secret 的 busy 许可并让最后
    // 一次 protect 结果可观测；commitNow 负责配置/凭据整份写盘。顺序反过来会
    // 把仍在飞 protect 的密文写成半成品。
    app::SecretStore::waitForPending(&logBus);
    AppConfig::instance().commitNow();
    // N01/N81：commitNow() 的整份提交会为每个秘密键调用 ConfigStore::remove/
    // setValue，在 macOS/Linux 上这些又派生新的异步 protect/remove 任务（尤其
    // "取消记住"删默认值秘密键的 remove，每次提交都会触发）。drain 之后再提交、
    // 提交又派生任务的竞态会让 worker 未结束 main() 就返回。这里循环 drain 到
    // 无新任务为止，并设上限防后端卡死时无限拖住退出。
    for (int round = 0; round < 3 && app::SecretStore::hasPendingTasks(); ++round) {
        app::SecretStore::waitForPending(&logBus);
    }

    return rc;
}
