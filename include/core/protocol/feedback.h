#ifndef CORE_PROTOCOL_FEEDBACK_H
#define CORE_PROTOCOL_FEEDBACK_H

#include <QMetaType>
#include <QString>

#include "core/protocol/http_reply.h"

namespace core {

// 面向用户的反馈严重程度。由发送方给出事实，界面不再靠中文字符串猜。
enum class FeedbackSeverity {
    Info,
    Warning,
    Error,
};

// 轻提示可点击“重试”实际执行的动作：L47 起不再一律等同余票查询。
enum class ToastAction {
    RetryQuery,
    RetryPaymentPage,
};

// 一条结构化反馈：正文、级别、是否可就地重试及重试动作。
// 界面据此决定落点：Error 进结果区/横幅，Warning/Info 进 toast 与日志。
struct FeedbackMessage {
    QString text;
    FeedbackSeverity severity = FeedbackSeverity::Info;
    bool retryable = false;
    ToastAction toastAction = ToastAction::RetryQuery;
    // M3/M4：失败类别决定横幅动作（重新登录/重试/仅查看日志），
    // nonBlocking 表示抓票仍在继续（混合模式候补本轮跳过），不置终态失败态。
    core::FailureCategory category = core::FailureCategory::None;
    bool nonBlocking = false;
};

} // namespace core

Q_DECLARE_METATYPE(core::FeedbackMessage)

#endif // CORE_PROTOCOL_FEEDBACK_H
