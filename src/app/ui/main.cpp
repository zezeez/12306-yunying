#include "app/ui/mainwindow.h"
#include "core/domain/literals.h"
#include <QApplication>
#include <QFile>
#include <QSplashScreen>
#include <QScreen>
#include <QTimeZone>
#include "app/ui/sysutil.h"
#include "net/nethelper.h"
#include "net/query/queryticket.h"
#include "net/loginclient.h"
#include "net/supportclient.h"
#include "version.h"


MainWindow *w;

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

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

    NetHelper nh;
    w = new MainWindow(&nh);
    w->setUp();
    w->setWindowTitle(QObject::tr("云映 ") + QObject::tr(THISVERSION));
    w->setWindowIcon(QIcon(_(":/icon/images/ticket.ico")));

    QList<QScreen *> screen = QGuiApplication::screens();
    if (!screen.isEmpty()) {
        QRect rect = screen[0]->geometry();
        w->move((rect.width() - w->width()) / 2, (rect.height() - w->height()) / 2);
    }

    splash->showMessage(QObject::tr("加载完成"),
                        Qt::AlignBottom | Qt::AlignLeft, Qt::white);
    splash->finish(w);
    delete splash;

    nh.login()->initLoginCookie();
    nh.login()->getLoginConf();
    nh.support()->checkUpdate();
    nh.query()->leftTicketInit();
#ifdef HAS_CDN
    w->getCdn();
#endif
    w->syncTime();
    w->show();

    return a.exec();
}
