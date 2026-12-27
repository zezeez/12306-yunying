#include "app/services/theme.h"

#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QGuiApplication>
#include <QStyleHints>

namespace app::theme {

namespace {

bool s_currentDark = false;

QPalette buildDarkPaletteTokens()
{
    // 与 main-dark.qss 顶部令牌同源：页面底 #171D26 / 卡片 #1F2933 /
    // 正文 #C9D6E4 / 弱提示 #8A97A8 / 选中底 #2E6CA8。
    QPalette pal;
    const QColor windowColor(QStringLiteral("#171D26"));
    const QColor baseColor(QStringLiteral("#1F2933"));
    const QColor textColor(QStringLiteral("#C9D6E4"));
    const QColor inputTextColor(QStringLiteral("#C9D6E4"));
    const QColor buttonColor(QStringLiteral("#2A3340"));
    const QColor disabledBg(QStringLiteral("#222932"));
    const QColor disabledText(QStringLiteral("#8A97A8"));

    pal.setColor(QPalette::Active, QPalette::Window, windowColor);
    pal.setColor(QPalette::Inactive, QPalette::Window, windowColor);
    pal.setColor(QPalette::Disabled, QPalette::Window, windowColor);
    pal.setColor(QPalette::Active, QPalette::WindowText, textColor);
    pal.setColor(QPalette::Inactive, QPalette::WindowText, textColor);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    pal.setColor(QPalette::Base, baseColor);
    pal.setColor(QPalette::Disabled, QPalette::Base, disabledBg);
    pal.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#1A212B")));
    pal.setColor(QPalette::Text, inputTextColor);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Button, buttonColor);
    pal.setColor(QPalette::Disabled, QPalette::Button, disabledBg);
    pal.setColor(QPalette::ButtonText, textColor);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    pal.setColor(QPalette::Highlight, QColor(QStringLiteral("#2E6CA8")));
    pal.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#FFFFFF")));
    pal.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#2C3742")));
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledText);
    pal.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#8A97A8")));
    pal.setColor(QPalette::Disabled, QPalette::PlaceholderText, disabledText);
    pal.setColor(QPalette::Link, QColor(QStringLiteral("#7FB3E8")));
    pal.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#A9C4E0")));
    pal.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#2A3440")));
    pal.setColor(QPalette::ToolTipText, QColor(QStringLiteral("#D5DCE6")));
    pal.setColor(QPalette::Mid, QColor(QStringLiteral("#1C2530")));
    pal.setColor(QPalette::Midlight, QColor(QStringLiteral("#263040")));
    pal.setColor(QPalette::Dark, QColor(QStringLiteral("#10141B")));
    pal.setColor(QPalette::Shadow, QColor(QStringLiteral("#3A4552")));
    pal.setColor(QPalette::BrightText, QColor(QStringLiteral("#FFFFFF")));
    return pal;
}

bool loadStylesheet(QApplication &app, bool dark, core::LogBus *log)
{
    const QString path = dark ? QStringLiteral(":/res/main-dark.qss")
                              : QStringLiteral(":/res/main.qss");
    QFile qss(path);
    if (qss.open(QFile::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
        qss.close();
        return true;
    }
    if (log != nullptr) {
        log->post(QStringLiteral("样式表打开失败（%1）：%2，回落浅色")
                      .arg(path, qss.errorString()));
    }
    return false;
}

} // namespace

QString modeSettingKey()
{
    // 键在 core 配置表里登记（configFields），否则写入会被拒。
    return QString::fromLatin1(core::kAppearanceTheme);
}

QString settingFromMode(Mode mode)
{
    switch (mode) {
    case Mode::Dark:
        return QStringLiteral("dark");
    case Mode::System:
        return QStringLiteral("system");
    case Mode::Light:
    default:
        return QStringLiteral("light");
    }
}

Mode modeFromSetting(const QString &value)
{
    const QString normalized = value.trimmed().toLower();
    if (normalized == QLatin1String("dark")) {
        return Mode::Dark;
    }
    if (normalized == QLatin1String("system")) {
        return Mode::System;
    }
    return Mode::Light;
}

Mode systemMode()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (QGuiApplication::instance() != nullptr
        && QGuiApplication::styleHints() != nullptr) {
        const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
        if (scheme == Qt::ColorScheme::Dark) {
            return Mode::Dark;
        }
        if (scheme == Qt::ColorScheme::Light) {
            return Mode::Light;
        }
    }
#endif
    return Mode::Light;
}

bool isDarkMode(Mode mode)
{
    return mode == Mode::Dark || (mode == Mode::System && systemMode() == Mode::Dark);
}

QPalette buildLightPalette()
{
    // M12：与 main.qss 顶部令牌同源的浅色令牌。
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

QPalette buildDarkPalette()
{
    return buildDarkPaletteTokens();
}

void applyTheme(QApplication &app, Mode mode, core::LogBus *log)
{
    const bool dark = isDarkMode(mode);
    if (dark) {
        app.setPalette(buildDarkPalette());
    } else {
        app.setPalette(buildLightPalette());
    }
    // 样式表打开失败时回落浅色 QSS，调色板保持与最终生效的样式表一致。
    const bool darkApplied = dark && loadStylesheet(app, true, log);
    if (!darkApplied) {
        loadStylesheet(app, false, log);
    }
    if (s_currentDark != darkApplied) {
        s_currentDark = darkApplied;
        Notifier::instance().emitDarkChanged(s_currentDark);
    }
    if (log != nullptr) {
        log->post(darkApplied ? QStringLiteral("已应用暗色主题（main-dark.qss）")
                              : QStringLiteral("已应用浅色主题（main.qss）"));
    }
}

bool currentDark()
{
    return s_currentDark;
}

Notifier &Notifier::instance()
{
    static Notifier notifier;
    return notifier;
}

void Notifier::emitDarkChanged(bool dark)
{
    emit darkChanged(dark);
}

} // namespace app::theme
