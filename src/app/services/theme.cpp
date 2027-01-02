#include "app/services/theme.h"

#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QGuiApplication>
#include <QStyle>
#include <QStyleHints>
#include <QVariant>
#include <QWidget>

namespace app::theme {

namespace {

bool s_currentDark = false;
Mode s_requestedMode = Mode::Light;
bool s_schemeWatcherInstalled = false;

struct ColorPair {
    const char *light;
    const char *dark;
};

// 唯一的 C++ 端颜色真相表：顺序必须与 theme.h 的 ColorRole 一致。
// QSS 侧的 main.qss / main-dark.qss 顶部令牌与本表同源。
const ColorPair kColorTable[] = {
    {"#F7F9FC", "#171D26"}, // Window
    {"#FFFFFF", "#1F2933"}, // Base
    {"#274B6D", "#C9D6E4"}, // Text
    {"#16568C", "#C9D6E4"}, // InputText
    {"#EAF3FC", "#2A3340"}, // Button
    {"#E7ECF1", "#2C3845"}, // DisabledBg（与 main.qss 禁用底同源）
    {"#5B6B7C", "#8A97A8"}, // DisabledText
    {"#F6F9FC", "#1A212B"}, // AlternateBase
    {"#2470B3", "#2E6CA8"}, // Highlight
    {"#FFFFFF", "#FFFFFF"}, // HighlightedText
    {"#DCE2E8", "#2C3742"}, // DisabledHighlight
    {"#5F6F80", "#8A97A8"}, // Placeholder
    {"#1F6FB2", "#7FB3E8"}, // Link
    {"#154D7D", "#A9C4E0"}, // LinkVisited
    {"#FFFFFF", "#2A3440"}, // ToolTipBase
    {"#274B6D", "#D5DCE6"}, // ToolTipText
    {"#C9D4DE", "#1C2530"}, // Mid
    {"#EEF1F4", "#263040"}, // Midlight
    {"#5B6B7C", "#10141B"}, // Dark
    {"#9AA7B4", "#3A4552"}, // Shadow
    {"#FFFFFF", "#FFFFFF"}, // BrightText
    {"#E5E7EB", "#3A4552"}, // ChartGrid
    {"#B91C1C", "#F28B82"}, // LogError
    {"#FEF08A", "#FEF08A"}, // LogHighlightBackground
    {"#78350F", "#78350F"}, // LogHighlightForeground
    {"#8EBDE4", "#8EBDE4"}, // ToastLink
    {"#FFFFFF", "#FFFFFF"}, // ToastLinkOnError
    {"#475569", "#8A97A8"}, // WeakText
    {"#E8F2FC", "#24384C"}, // TableSelectedBackground
    {"#177235", "#5BD39B"}, // StockAvailable
    {"#5F6B7A", "#8A97A8"}, // StockNone
    {"#A14A08", "#F5C15C"}, // StockWarning
    {"#B45309", "#F5C15C"}, // Price
    {"#000000", "#C9D6E4"}, // TableBlack
    {"#1565C0", "#8FC1EE"}, // TrainBlue
    {"#A23B5E", "#F0A6C0"}, // TimeAccent
    {"#4B5563", "#8A97A8"}, // DurationText
    {"#FFFFFF", "#24384C"}, // ActionBackground
    {"#8BA3BE", "#54718F"}, // ActionBorder
    {"#16568C", "#C9D6E4"}, // ActionText
    {"#EEF2F6", "#1A212B"}, // ActionDisabledBg
    {"#CBD5E1", "#334152"}, // ActionDisabledBorder
    {"#475569", "#8A97A8"}, // ActionDisabledText
    {"#B9D9F5", "#2E4F6B"}, // ActionPressedBg
    {"#16568C", "#8FC1EE"}, // ActionPressedBorder
    {"#0D3E68", "#FFFFFF"}, // ActionPressedText
    {"#C7E0FA", "#2C4A64"}, // ActionHoverBg
    {"#1F6FB2", "#8FC1EE"}, // ActionHoverBorder
    {"#123B6D", "#E6F0FA"}, // ActionHoverText
    {"#DCEBFC", "#24384C"}, // ActionSelectedBg
    {"#1F6FB2", "#8FC1EE"}, // ActionSelectedBorder
    {"#123B6D", "#8FC1EE"}, // ActionSelectedText
    {"#EAF3FC", "#2C445C"}, // ActionActiveBg
    {"#1F6FB2", "#8FC1EE"}, // ActionActiveBorder
    {"#123B6D", "#E6F0FA"}, // ActionActiveText
    {"#0D3E68", "#F5C15C"}, // ActionFocusRing
};
static_assert(static_cast<int>(ColorRole::Last) ==
                  static_cast<int>(sizeof(kColorTable) / sizeof(kColorTable[0])),
              "ColorRole 与颜色表条目数必须一致");

QPalette buildDarkPaletteTokens()
{
    QPalette pal;
    auto c = [](ColorRole role) { return color(role, true); };
    pal.setColor(QPalette::Window, c(ColorRole::Window));
    pal.setColor(QPalette::WindowText, c(ColorRole::Text));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Base, c(ColorRole::Base));
    pal.setColor(QPalette::Disabled, QPalette::Base, c(ColorRole::DisabledBg));
    pal.setColor(QPalette::AlternateBase, c(ColorRole::AlternateBase));
    pal.setColor(QPalette::Text, c(ColorRole::Text));
    pal.setColor(QPalette::Disabled, QPalette::Text, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Button, c(ColorRole::Button));
    pal.setColor(QPalette::Disabled, QPalette::Button, c(ColorRole::DisabledBg));
    pal.setColor(QPalette::ButtonText, c(ColorRole::Text));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Highlight, c(ColorRole::Highlight));
    pal.setColor(QPalette::HighlightedText, c(ColorRole::HighlightedText));
    pal.setColor(QPalette::Disabled, QPalette::Highlight, c(ColorRole::DisabledHighlight));
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::PlaceholderText, c(ColorRole::Placeholder));
    pal.setColor(QPalette::Disabled, QPalette::PlaceholderText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Link, c(ColorRole::Link));
    pal.setColor(QPalette::LinkVisited, c(ColorRole::LinkVisited));
    pal.setColor(QPalette::ToolTipBase, c(ColorRole::ToolTipBase));
    pal.setColor(QPalette::ToolTipText, c(ColorRole::ToolTipText));
    pal.setColor(QPalette::Mid, c(ColorRole::Mid));
    pal.setColor(QPalette::Midlight, c(ColorRole::Midlight));
    pal.setColor(QPalette::Dark, c(ColorRole::Dark));
    pal.setColor(QPalette::Shadow, c(ColorRole::Shadow));
    pal.setColor(QPalette::BrightText, c(ColorRole::BrightText));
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

void installSystemSchemeWatcher()
{
    if (s_schemeWatcherInstalled) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QStyleHints *hints = QGuiApplication::styleHints();
    if (hints == nullptr) {
        return;
    }
    s_schemeWatcherInstalled = true;
    QObject::connect(hints, &QStyleHints::colorSchemeChanged, hints,
                     [](Qt::ColorScheme) {
                         // 只有“跟随系统”模式才运行中响应系统深浅色切换；
                         // 手工锁定浅色/深色时忽略系统变化。
                         if (s_requestedMode == Mode::System && qApp != nullptr) {
                             applyTheme(*qApp, Mode::System, nullptr);
                         }
                     });
#endif
}

void applyStyleRole(QWidget *widget, const QString &objectName)
{
    if (widget == nullptr || widget->objectName() == objectName) {
        return;
    }
    widget->setObjectName(objectName);
    repolish(widget);
}

void applyStyleProperty(QWidget *widget, const char *name, const QVariant &value)
{
    if (widget == nullptr || widget->property(name) == value) {
        return;
    }
    widget->setProperty(name, value);
    repolish(widget);
}

} // namespace

QColor color(ColorRole role, bool dark)
{
    const int index = static_cast<int>(role);
    if (index < 0 || index >= static_cast<int>(ColorRole::Last)) {
        return QColor();
    }
    return QColor(QString::fromLatin1(dark ? kColorTable[index].dark
                                          : kColorTable[index].light));
}

QColor color(ColorRole role)
{
    return color(role, currentDark());
}

QString modeSettingKey()
{
    // 键在 core 配置表里登记（configFields），否则写入会被拒。
    return QString::fromLatin1(core::kAppearanceTheme);
}

QStringList topGradientPresets()
{
    return {QStringLiteral("none"), QStringLiteral("pinkblue"), QStringLiteral("bluecyan"),
            QStringLiteral("sunset"), QStringLiteral("mint"), QStringLiteral("lavender")};
}

QString topGradientSettingKey()
{
    return QString::fromLatin1(core::kAppearanceTopGradient);
}

QString effectiveTopGradient(const QString &gradientSetting, const QString &themeSetting)
{
    // 显式设置优先（unknown 值回落 none）；旧版带 -gradient 的主题值迁移到粉蓝预设。
    const QString normalized = gradientSetting.trimmed().toLower();
    if (topGradientPresets().contains(normalized) && normalized != QLatin1String("none")) {
        return normalized;
    }
    if (themeSetting.trimmed().toLower().endsWith(QLatin1String("-gradient"))) {
        return QStringLiteral("pinkblue");
    }
    return QStringLiteral("none");
}

void applyHeaderGradient(QWidget *menuBar, QWidget *topBar, const QString &presetId)
{
    // QSS 属性选择器 [headerGradient="<id>"] 匹配；none 没有对应规则，走默认背景。
    for (QWidget *widget : {menuBar, topBar}) {
        if (widget == nullptr) {
            continue;
        }
        if (widget->property("headerGradient") != QVariant(presetId)) {
            widget->setProperty("headerGradient", presetId);
            repolish(widget);
        }
    }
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
    if (normalized == QLatin1String("dark")
        || normalized == QLatin1String("dark-gradient")) {
        return Mode::Dark;
    }
    if (normalized == QLatin1String("system")) {
        return Mode::System;
    }
    // light / light-gradient（渐变顶栏只是外观变体，调色板仍按浅色算）。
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
    QPalette pal;
    auto c = [](ColorRole role) { return color(role, false); };
    pal.setColor(QPalette::Window, c(ColorRole::Window));
    pal.setColor(QPalette::WindowText, c(ColorRole::Text));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Base, c(ColorRole::Base));
    pal.setColor(QPalette::Disabled, QPalette::Base, c(ColorRole::DisabledBg));
    pal.setColor(QPalette::AlternateBase, c(ColorRole::AlternateBase));
    pal.setColor(QPalette::Text, c(ColorRole::Text));
    pal.setColor(QPalette::Disabled, QPalette::Text, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Button, c(ColorRole::Button));
    pal.setColor(QPalette::Disabled, QPalette::Button, c(ColorRole::DisabledBg));
    pal.setColor(QPalette::ButtonText, c(ColorRole::InputText));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Highlight, c(ColorRole::Highlight));
    pal.setColor(QPalette::HighlightedText, c(ColorRole::HighlightedText));
    pal.setColor(QPalette::Disabled, QPalette::Highlight, c(ColorRole::DisabledHighlight));
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::PlaceholderText, c(ColorRole::Placeholder));
    pal.setColor(QPalette::Disabled, QPalette::PlaceholderText, c(ColorRole::DisabledText));
    pal.setColor(QPalette::Link, c(ColorRole::Link));
    pal.setColor(QPalette::LinkVisited, c(ColorRole::LinkVisited));
    pal.setColor(QPalette::ToolTipBase, c(ColorRole::ToolTipBase));
    pal.setColor(QPalette::ToolTipText, c(ColorRole::ToolTipText));
    pal.setColor(QPalette::Mid, c(ColorRole::Mid));
    pal.setColor(QPalette::Midlight, c(ColorRole::Midlight));
    pal.setColor(QPalette::Dark, c(ColorRole::Dark));
    pal.setColor(QPalette::Shadow, c(ColorRole::Shadow));
    pal.setColor(QPalette::BrightText, c(ColorRole::BrightText));
    return pal;
}

QPalette buildDarkPalette()
{
    return buildDarkPaletteTokens();
}

void applyTheme(QApplication &app, Mode mode, core::LogBus *log)
{
    s_requestedMode = mode;
    if (mode == Mode::System) {
        installSystemSchemeWatcher();
    }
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

void repolish(QWidget *widget)
{
    if (widget == nullptr || widget->style() == nullptr) {
        return;
    }
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

void setStyleRole(QWidget *widget, const QString &objectName)
{
    applyStyleRole(widget, objectName);
}

void setStyleProperty(QWidget *widget, const char *name, const QVariant &value)
{
    applyStyleProperty(widget, name, value);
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
