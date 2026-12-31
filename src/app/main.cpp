#include "app/services/qti18n.h"
#include "app/services/theme.h"
#include "app/shell/appruntime.h"

#include "core/config/config_service.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include "net/net_meta_types.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFont>
#include <QGuiApplication>
#include <QStyle>
#include <QStyleFactory>

int main(int argc, char *argv[])
{
    // M33：必须在 QGuiApplication 构造之前设置缩放取整策略；PassThrough 保留
    // 125%/150% 等真实缩放比，由按 DPR 取图的代码精确给出物理像素。
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication a(argc, argv);
    // 跨线程排队信号用到的元类型在启动最早期一次注册，不依赖任何对象先被构造。
    net::registerNetMetaTypes();
    if (QStyle *fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
        a.setStyle(fusion);
    }

    // 日志总线提前创建：翻译/主题在启动早期加载，LogBus 会先缓冲日志，
    // LogDock::wireLogBus() 订阅后 flushBuffered() 统一回放，失败不再静默。
    core::LogBus logBus;

    // 标准按钮/标题用 Qt 自带简体中文翻译（Close/Yes/No/OK/Warning 等），
    // 与中文界面一致。加载失败与 QSS 打开失败均写入 LogBus 留痕。
    app::installQtChineseTranslator(a, logBus);

    // 全局字体：优先 Windows 常见中文字体，缺失时回落到 Qt 默认。
    // 控件只调整字重与字号，不再各自写死“宋体 9pt”。
    QFont appFont;
    appFont.setFamilies({QStringLiteral("Microsoft YaHei UI"),
                         QStringLiteral("Microsoft YaHei"),
                         QStringLiteral("PingFang SC"),
                         QStringLiteral("Noto Sans CJK SC")});
    appFont.setPointSize(10);
    a.setFont(appFont);

    QCoreApplication::setOrganizationName(_("yuny"));
    QCoreApplication::setOrganizationDomain(_("op9.top"));
    QCoreApplication::setApplicationName(_("云映"));

    // 配置在界面线程构造并发布首份快照：网络线程只读快照，
    // 避免 AppConfig 的首次构造与读盘发生在网络线程。
    core::ConfigService configService;

    // #12：按用户设置应用浅色/深色/跟随系统主题（QSS 变体 + 调色板）。
    // 缺省 light 保持既有外观；切换在设置页触发 applyTheme 即时生效。
    app::theme::applyTheme(
        a, app::theme::modeFromSetting(
               configService.value(app::theme::modeSettingKey(), _("light")).toString()),
        &logBus);

    // 组合根只做装配：启动/停机顺序、网络对象图与 CDN 门面都在 AppRuntime 内。
    app::AppRuntime runtime(a, logBus, configService);
    return runtime.run();
}
