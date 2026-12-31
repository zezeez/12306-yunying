#ifndef APP_SERVICES_THEME_H
#define APP_SERVICES_THEME_H

#include <QColor>
#include <QPalette>
#include <QString>
#include <QObject>

class QApplication;
class QVariant;
class QWidget;

namespace core {
class LogBus;
}

namespace app::theme {

// 外观主题模式：浅色（默认，保持既有外观）/ 深色 / 跟随系统。
// 颜色角色表：C++ 端所有主题相关颜色统一从这里取，禁止再在业务文件写 hex；
// 这套值同时与 main.qss / main-dark.qss 顶部令牌保持同源（改色时两边一起改）。
enum class ColorRole {
    Window,
    Base,
    Text,
    InputText,
    Button,
    DisabledBg,
    DisabledText,
    AlternateBase,
    Highlight,
    HighlightedText,
    DisabledHighlight,
    Placeholder,
    Link,
    LinkVisited,
    ToolTipBase,
    ToolTipText,
    Mid,
    Midlight,
    Dark,
    Shadow,
    BrightText,
    ChartGrid,
    LogError,
    LogHighlightBackground,
    LogHighlightForeground,
    ToastLink,
    ToastLinkOnError,
    WeakText,
    TableSelectedBackground,
    StockAvailable,
    StockNone,
    StockWarning,
    Price,
    TableBlack,
    TrainBlue,
    TimeAccent,
    DurationText,
    ActionBackground,
    ActionBorder,
    ActionText,
    ActionDisabledBg,
    ActionDisabledBorder,
    ActionDisabledText,
    ActionPressedBg,
    ActionPressedBorder,
    ActionPressedText,
    ActionHoverBg,
    ActionHoverBorder,
    ActionHoverText,
    ActionSelectedBg,
    ActionSelectedBorder,
    ActionSelectedText,
    ActionActiveBg,
    ActionActiveBorder,
    ActionActiveText,
    ActionFocusRing,
    Last,
};

// 按给定明暗取语义色；不传 dark 时使用当前已应用主题。
QColor color(ColorRole role, bool dark);
QColor color(ColorRole role);

// 以下 objectName / 动态属性名被 QSS 直接匹配，集中声明避免字符串散落。
namespace names {
inline constexpr char kPrimaryButton[] = "primaryButton";
inline constexpr char kDangerButton[] = "dangerButton";
inline constexpr char kSecondaryButton[] = "secondaryButton";
inline constexpr char kErrorProperty[] = "error";
inline constexpr char kToneProperty[] = "tone";
} // namespace names

// 统一重刷 QSS：改 objectName 或动态属性后调用，避免各处手写 unpolish/polish。
void repolish(QWidget *widget);
void setStyleRole(QWidget *widget, const QString &objectName);
void setStyleProperty(QWidget *widget, const char *name, const QVariant &value);

enum class Mode {
    Light,
    Dark,
    System,
};

// 配置键 Appearance/Theme ∈ {light, dark, system}，缺省 light。
QString modeSettingKey();
QString settingFromMode(Mode mode);
Mode modeFromSetting(const QString &value);
// 跟随系统：读 QStyleHints::colorScheme（Qt 6.8+），读不到时按浅色处理。
// applyTheme(Mode::System) 后监听 colorSchemeChanged，运行中切换系统深浅色即时生效。
Mode systemMode();
// 解析 System 后的最终明暗。
bool isDarkMode(Mode mode);

QPalette buildLightPalette();
QPalette buildDarkPalette();

// 应用主题：按模式加载 :/res/main.qss 或 :/res/main-dark.qss 并设置对应
// 调色板（Fusion 风格由调用方先固定）。重复调用整体 setStyleSheet/setPalette，
// 切换即时生效；加载失败写 LogBus 留痕并回落浅色。
void applyTheme(QApplication &app, Mode mode, core::LogBus *log);

// 当前已应用的是否暗色：供图表网格色、日志错误色等 C++ 端颜色引用。
bool currentDark();

// 主题变化通知：C++ 端着色对象（图表网格、日志错误行等）订阅它即时刷新。
class Notifier : public QObject
{
    Q_OBJECT
public:
    static Notifier &instance();
    void emitDarkChanged(bool dark);

signals:
    void darkChanged(bool dark);

private:
    Notifier() = default;
};

} // namespace app::theme

#endif // APP_SERVICES_THEME_H
