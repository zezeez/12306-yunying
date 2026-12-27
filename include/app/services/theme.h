#ifndef APP_SERVICES_THEME_H
#define APP_SERVICES_THEME_H

#include <QPalette>
#include <QString>
#include <QObject>

class QApplication;

namespace core {
class LogBus;
}

namespace app::theme {

// 外观主题模式：浅色（默认，保持既有外观）/ 深色 / 跟随系统。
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
