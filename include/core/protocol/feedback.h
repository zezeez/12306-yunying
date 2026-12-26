#ifndef CORE_PROTOCOL_FEEDBACK_H
#define CORE_PROTOCOL_FEEDBACK_H

#include <QMetaType>
#include <QString>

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
};

} // namespace core

Q_DECLARE_METATYPE(core::FeedbackMessage)

#endif // CORE_PROTOCOL_FEEDBACK_H
