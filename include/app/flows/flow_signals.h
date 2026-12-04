#ifndef APP_FLOW_SIGNALS_H
#define APP_FLOW_SIGNALS_H

#include <QMetaType>

#include <functional>

// Flow 只描述"发生了什么、需要界面做什么"，不认识任何控件。
//
// 回调带在信号上：界面弹完框把用户选择回传给流程，流程据此继续或放弃状态迁移。
// 这样单测可以直接把假 view 接到信号上，同步驱动 yes/no 两条分支。
using FlowConfirmation = std::function<void(bool)>;
Q_DECLARE_METATYPE(FlowConfirmation)

// 渲染风格也是意图的一部分：view 决定用 QMessageBox 还是自定义版本对话框，
// flow 只说这是普通询问、警告还是更新说明。
enum class FlowPromptStyle { Question, Warning, VersionInfo };
Q_DECLARE_METATYPE(FlowPromptStyle)

#endif // APP_FLOW_SIGNALS_H
