#ifndef APP_SERVICES_UI_METRICS_H
#define APP_SERVICES_UI_METRICS_H

// 界面尺寸常量集中表：避免像素值散落在各个视图文件里。
// 这些是逻辑像素基线值；需要随字体缩放的窗口阈值已按字体度量计算，
// 其余固定尺寸保持与既有 QSS / 布局预算一致，调整外观时只改这一处。
namespace app::ui {

// 主窗口顶部/结果区按钮
inline constexpr int kGrabButtonMinHeight = 38;
inline constexpr int kCompactButtonHeight = 30;
inline constexpr int kLinkButtonMinWidth = 56;
inline constexpr int kLinkButtonMinHeight = 28;

// 主分栏与右侧抢票清单
inline constexpr int kSplitterDefaultResultWidth = 900;
inline constexpr int kSplitterDefaultListWidth = 320;
inline constexpr int kSplitterHandleWidth = 8;
inline constexpr int kListPanelMinWidth = 250;
inline constexpr int kListPanelMaxWidth = 380;
inline constexpr int kChecklistScrollMinHeight = 140;

// 日志 Dock：内容 sizeHint 目标高度与默认停靠高度
inline constexpr int kLogDockContentHeight = 246;
inline constexpr int kLogDockDefaultDockHeight = 280;
inline constexpr int kLogDockMinDockHeight = 240;
inline constexpr int kLogDockPreferredHeight = 305;

// 适配字体缩放的窄窗阈值：基础像素宽度与 em 下限
inline constexpr int kCompactThresholdBaseWidth = 1100;
inline constexpr int kCompactThresholdMinEm = 60;

// Toast
inline constexpr int kToastMinWidth = 360;
inline constexpr int kToastBottomMargin = 24;
inline constexpr int kToastHostGutter = 48;

// 设置对话框
inline constexpr int kSettingsSidebarMinWidth = 124;
inline constexpr int kSettingsSidebarTextPadding = 32;

// 各对话框默认尺寸
inline constexpr int kSeatDialogWidth = 300;
inline constexpr int kSeatDialogHeight = 280;
inline constexpr int kFilterDialogWidth = 520;
inline constexpr int kFilterDialogHeight = 320;
inline constexpr int kCdnIpEditMinHeight = 150;
inline constexpr int kLoginDialogMinWidth = 400;
inline constexpr int kLoginDialogWidth = 420;
// 扫码登录二维码展示位边长（逻辑像素）：二维码原图按此尺寸缩放，
// 保证图与外框一致，不同状态下外框不跳动。
inline constexpr int kQrCodeDisplaySize = 200;
inline constexpr int kTrainNoListMinWidth = 300;

// 控件最小高度/宽度
inline constexpr int kLoginPasswordToggleMinWidth = 44;
inline constexpr int kRemindLabelMinHeight = 18;
inline constexpr int kSmsInputMinHeight = 20;
inline constexpr int kLoginButtonMinHeight = 34;
inline constexpr int kLoginButtonMinWidth = 180;

} // namespace app::ui

#endif // APP_SERVICES_UI_METRICS_H
