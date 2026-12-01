#include "utils/secret_store.h"
#include "app/ui/mainwindow.h"

#include "core/domain/literals.h"

#include <QApplication>

#include <QThread>

#include <QFile>

#include <QDir>

#include <QStandardPaths>

#include <QTextStream>

#include <QDateTime>

#include <QSplashScreen>

#include <QScreen>

#include <QTimeZone>

#include "utils/sysutil.h"

#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"

#include "core/log/log_bus.h"

#include "net/networkexecutor.h"
#include "net/networkstack.h"

#include "net/iqueryservice.h"

#include "net/iloginservice.h"

#include "net/isupportservice.h"

#include "version.h"





int main(int argc, char *argv[])

{

    QApplication a(argc, argv);



    // 跨线程投递乘车人快照需要元类型支持。



    QFile qss(QStringLiteral(":/res/main.qss"));

    if (qss.open(QFile::ReadOnly)) {

        a.setStyleSheet(qss.readAll());

        qss.close();

    }



    QSplashScreen *splash = new QSplashScreen;

    splash->setPixmap(QPixmap(QStringLiteral(":/icon/images/splash.jpeg")));

    splash->show();



    splash->showMessage(QObject::tr("正在加载资源..."),

                        Qt::AlignBottom | Qt::AlignLeft, Qt::white);



    splash->showMessage(QObject::tr("正在加载站点数据..."),

                        Qt::AlignBottom | Qt::AlignLeft, Qt::white);



    QCoreApplication::setOrganizationName(_("yuny"));

    QCoreApplication::setOrganizationDomain(_("op9.top"));

    QCoreApplication::setApplicationName(_("云映"));



    // 配置在界面线程构造并发布首份快照：网络线程只读快照，

    // 避免 AppConfig 的首次构造与读盘发生在网络线程。

    // 秘密编解码必须先于配置装载安装好：ConfigData::loadFromStore() 要用它把
    // 邮箱授权码等密文解成明文（core 只认接口，具体实现在 app 层）。
    app::SecretStore::install();

    AppConfig::instance().publish();



    // 日志总线在界面线程创建：网络线程只往里投递文本，界面直接读，

    // 任何一侧析构它都不会发生在“别人的线程”里。

    core::LogBus logBus;



    // 网络栈整体在工作线程内构造：QNetworkAccessManager、CookieJar、各项 QTimer

    // 的线程亲和性都取构造线程，构造完再 moveToThread 会让它们留在界面线程。

    QThread netThread;

    netThread.setObjectName(QStringLiteral("net"));

    // 上下文对象同样属于网络线程：构造与 delete 都在网络线程里做，

    // 不再出现“网络线程创建、界面线程析构”的亲和性违例。

    QObject *netContext = new QObject;

    netContext->moveToThread(&netThread);

    netThread.start();


    net::NetworkStack *stack = nullptr;
    QMetaObject::invokeMethod(netContext, [&stack, &logBus]() { stack = new net::NetworkStack(logBus); },

                              Qt::BlockingQueuedConnection);

    // 界面只拿「投递命令 + 事件总线 + 日志总线 + 五个域接口」，不再有一个能构造整个
    // 网络栈的门面对象；组合根（NetworkStack）只存在于网络线程里。
    MainWindow *mainWindow = new MainWindow(stack->executor(), stack->events(), stack->logBus(),
                                            stack->support(), stack->login(), stack->pay(),
                                            stack->query(), stack->orderFlowService(),
                                            &AppConfig::instance().data());

    mainWindow->setUp();

    mainWindow->setWindowTitle(QObject::tr("云映 ") + QObject::tr(THISVERSION));

    mainWindow->setWindowIcon(QIcon(_(":/icon/images/ticket.ico")));



    QList<QScreen *> screen = QGuiApplication::screens();

    if (!screen.isEmpty()) {

        QRect rect = screen[0]->geometry();

        mainWindow->move((rect.width() - mainWindow->width()) / 2, (rect.height() - mainWindow->height()) / 2);

    }



    splash->showMessage(QObject::tr("加载完成"),

                        Qt::AlignBottom | Qt::AlignLeft, Qt::white);

    splash->finish(mainWindow);

    delete splash;



    stack->executor()->post([stack]() {
        stack->login()->initLoginCookie();
        stack->login()->getLoginConf();
        stack->support()->checkUpdate();
        stack->query()->leftTicketInit();
    });


    mainWindow->syncTime();

    mainWindow->show();



    const int rc = a.exec();



    // 先收界面对象：组件的定时器与连接还引用着域接口指针，等网络栈删掉再析构
    // 它们就会留下悬空指针（进程反正要退出，但“靠退出掩盖”不该是设计）。

    delete mainWindow;

    QMetaObject::invokeMethod(netContext, [stack]() { delete stack; }, Qt::BlockingQueuedConnection);

    // 上下文对象也在它自己的线程里删：事件循环还在跑，删完再 quit。

    QMetaObject::invokeMethod(netContext, [netContext]() { delete netContext; },

                              Qt::BlockingQueuedConnection);

    netThread.quit();

    netThread.wait();

    // 配置最后一次落盘：去抖提交可能还没触发，退出前把完整模型写一遍，
    // 保证"界面点过的每一项"都等于磁盘上的值。
    AppConfig::instance().commitNow();

    return rc;

}

