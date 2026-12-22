#include "app/shell/appruntime.h"

#include "core/config/config_service.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QFont>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    // 标准按钮/标题用 Qt 自带简体中文翻译（Close/Yes/No/OK/Warning 等），
    // 与中文界面一致。翻译器须活到事件循环结束，故挂在 application 上。
    auto *qtTranslator = new QTranslator(&a);
    if (qtTranslator->load(QLocale(QLocale::Chinese, QLocale::China),
                           QStringLiteral("qtbase"), QStringLiteral("_"),
                           QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        a.installTranslator(qtTranslator);
    }

    // 全局字体：优先 Windows 常见中文字体，缺失时回落到 Qt 默认。
    // 控件只调整字重与字号，不再各自写死“宋体 9pt”。
    QFont appFont;
    appFont.setFamilies({QStringLiteral("Microsoft YaHei UI"),
                         QStringLiteral("Microsoft YaHei"),
                         QStringLiteral("PingFang SC"),
                         QStringLiteral("Noto Sans CJK SC")});
    appFont.setPointSize(10);
    a.setFont(appFont);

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

    // 配置在界面线程构造并发布首份快照：网络线程只读快照，
    // 避免 AppConfig 的首次构造与读盘发生在网络线程。
    core::ConfigService configService;

    // 组合根只做装配：启动/停机顺序、网络对象图与 CDN 门面都在 AppRuntime 内。
    app::AppRuntime runtime(a, logBus, configService);
    return runtime.run();
}
