#include "app/shell/appruntime.h"

#include "core/config/config_service.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QTranslator>

namespace {

// M12：固定浅色主题令牌（与 main.qss 顶部令牌注释同源）。Windows 11 / macOS 的
// 原生样式会跟随系统提供深色调色板，若只给 QSS 不写 QPalette/QStyle，裸标签与
// 勾选指示器会出现白底白字或深色框压浅底。这里在应用 QSS 前固定浅色调色板与 Fusion 风格。
QPalette buildLightPalette()
{
    QPalette pal;
    const QColor windowColor(QStringLiteral("#F7F9FC"));
    const QColor baseColor(QStringLiteral("#FFFFFF"));
    const QColor textColor(QStringLiteral("#274B6D"));
    const QColor inputTextColor(QStringLiteral("#16568C"));
    const QColor buttonColor(QStringLiteral("#EAF3FC"));
    const QColor disabledBg(QStringLiteral("#EEF1F4"));
    const QColor disabledText(QStringLiteral("#5B6B7C"));

    pal.setColor(QPalette::Active, QPalette::Window, windowColor);
    pal.setColor(QPalette::Inactive, QPalette::Window, windowColor);
    pal.setColor(QPalette::Disabled, QPalette::Window, windowColor);
    pal.setColor(QPalette::Active, QPalette::WindowText, textColor);
    pal.setColor(QPalette::Inactive, QPalette::WindowText, textColor);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    pal.setColor(QPalette::Base, baseColor);
    pal.setColor(QPalette::Disabled, QPalette::Base, disabledBg);
    pal.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#F6F9FC")));
    pal.setColor(QPalette::Text, textColor);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Button, buttonColor);
    pal.setColor(QPalette::Disabled, QPalette::Button, disabledBg);
    pal.setColor(QPalette::ButtonText, inputTextColor);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    pal.setColor(QPalette::Highlight, QColor(QStringLiteral("#2470B3")));
    pal.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#FFFFFF")));
    pal.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#DCE2E8")));
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledText);
    pal.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#5F6F80")));
    pal.setColor(QPalette::Disabled, QPalette::PlaceholderText, disabledText);
    pal.setColor(QPalette::Link, QColor(QStringLiteral("#1F6FB2")));
    pal.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#154D7D")));
    pal.setColor(QPalette::ToolTipBase, baseColor);
    pal.setColor(QPalette::ToolTipText, textColor);
    pal.setColor(QPalette::Mid, QColor(QStringLiteral("#C9D4DE")));
    pal.setColor(QPalette::Midlight, QColor(QStringLiteral("#EEF1F4")));
    pal.setColor(QPalette::Dark, QColor(QStringLiteral("#5B6B7C")));
    pal.setColor(QPalette::Shadow, QColor(QStringLiteral("#9AA7B4")));
    pal.setColor(QPalette::BrightText, QColor(QStringLiteral("#FFFFFF")));
    return pal;
}

} // namespace

int main(int argc, char *argv[])
{
    // M33：必须在 QGuiApplication 构造之前设置缩放取整策略；PassThrough 保留
    // 125%/150% 等真实缩放比，由按 DPR 取图的代码精确给出物理像素。
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication a(argc, argv);
    if (QStyle *fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
        a.setStyle(fusion);
    }
    a.setPalette(buildLightPalette());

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
