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
#include "app/ui/sysutil.h"
#include "core/data/appdata.h"
#include "net/nethelper.h"
#include "net/query/queryticket.h"
#include "net/loginclient.h"
#include "net/supportclient.h"
#include "version.h"


int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    // 跨线程投递乘车人快照需要元类型支持。
    qRegisterMetaType<QVector<PassengerInfo>>("QVector<PassengerInfo>");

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
    AppConfig::instance().publish();

    // 网络栈整体在工作线程内构造：QNetworkAccessManager、CookieJar、各项 QTimer
    // 的线程亲和性都取构造线程，构造完再 moveToThread 会让它们留在界面线程。
    QThread netThread;
    netThread.setObjectName(QStringLiteral("net"));
    QObject netContext;
    netContext.moveToThread(&netThread);
    netThread.start();
    NetHelper *nh = nullptr;
    QMetaObject::invokeMethod(&netContext, [&nh]() { nh = new NetHelper; }, Qt::BlockingQueuedConnection);
    MainWindow *mainWindow = new MainWindow(nh);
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

    nh->post([nh]() {
        nh->login()->initLoginCookie();
        nh->login()->getLoginConf();
        nh->support()->checkUpdate();
        nh->query()->leftTicketInit();
    });
#ifdef HAS_CDN
    mainWindow->getCdn();
#endif
    mainWindow->syncTime();
    mainWindow->show();

    const int rc = a.exec();
    QMetaObject::invokeMethod(&netContext, [nh]() { delete nh; }, Qt::BlockingQueuedConnection);
    netThread.quit();
    netThread.wait();
    return rc;
}
