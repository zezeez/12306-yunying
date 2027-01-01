#ifndef APP_UI_NOTIFICATIONSERVICE_H
#define APP_UI_NOTIFICATIONSERVICE_H

#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <atomic>
#include <memory>

#include "app/services/mailrequestregistry.h"
#include "core/notify/ticketed_notice.h"
#include "core/protocol/webhook.h"
#include "core/protocol/wxnotify.h"
#include "net/transport/networkexecutor.h"

class ConfigData;
class SimpleSmtpEmail;
namespace core { class LogBus; }
namespace net { class NetworkExecutor; }
class ISupportService;

namespace app {

// 通知投递的结构化结论：界面按此决定视觉状态，不再解析中文文案。
enum class DeliveryState { Success, Failure, Pending };

// 通知投递： SMTP 邮件与微信通知的发送、重试与状态回执。
//
// 它不属于任何对话框：订单结果先落到这里，SettingDialog 只负责编辑配置，
// 因此通知能否发出不再取决于设置页是否存活。
class NotificationService : public QObject
{
    Q_OBJECT
public:
    explicit NotificationService(net::NetworkExecutor *executor, ISupportService *support,
                                 const ConfigData *config, core::LogBus *log,
                                 QObject *parent = nullptr);
    ~NotificationService() override;

    // 出票事实 → 通知文案/HTML。纯函数：不依赖网络栈与配置，
    // 可以在不启动程序的情况下测试模板与本地化。
    static QString ticketedMessage(const core::notify::TicketedNotice &notice,
                                   bool activePay);
    static QString ticketedMailHtml(const core::notify::TicketedNotice &notice);
    // Webhook 请求体：按配置的格式把消息包成 JSON（纯函数，可脱离网络单测）。
    static QByteArray webhookPayload(const QString &message, const QString &format);
    // Webhook 地址校验：仅接受带主机名的 http/https URL。
    static bool isValidWebhookUrl(const QString &url);

public slots:
    // 唯一出票通知入口：由它决定生成什么文案、走哪些渠道。
    void sendTicketedNotification(const core::notify::TicketedNotice &notice);
    void sendMail(const QString &content);
    void sendTestMail();
    void sendWxNotify(const QString &message);
    // 微信通知的回执与状态：载荷已经是 core 里的值类型，本层不再解协议 JSON。
    void onWxNotifyReply(const core::WxNotifyReply &reply);
    void onWxNotifyStatus(const core::WxNotifyStatus &status);
    // Webhook 通知与回执。
    void sendWebhook(const QString &message);
    void onWebhookReply(const core::WebhookReply &reply);

signals:
    void mailStatus(const QString &message);
    // 与 mailStatus 同一次投递的枚举结论，供设置页着色，不依赖自然语言。
    void mailResult(app::DeliveryState state, const QString &message);
    void wxNotifyStatus(const QString &message);
    void webhookStatus(const QString &message);
    // 与 webhookStatus 同一次投递的结构化结论，设置页据此着色。
    void webhookResult(app::DeliveryState state, const QString &message);
    // 出票通知渠道投递汇总（ticketed=true 才由主窗口落到成功横幅；
    // 设置页的“测试发送”不触发主窗口告警）。
    void deliveryResult(const QString &channel, bool success,
                        const QString &message, bool ticketed);
    // 用户主动关闭的渠道不是「发送失败」，单独发布中性事实供设置引导。
    void deliveryChannelDisabled(const QString &channel, const QString &message, bool ticketed);

protected:
    // 创建一个独立的 SMTP 会话。
    //
    // 每次发送一个自己的会话：会话是有状态的协议机，两个发送共用一个，
    // 等于让第二封走进第一封的半截协议里。测试用它换掉真实的会话。
    virtual SimpleSmtpEmail *createSmtpSession();

private:
    void sendMailWork(const QString &content);
    void log(const QString &message);
    void emitMailStatus(DeliveryState state, const QString &message);
    void emitWebhookStatus(DeliveryState state, const QString &message);
    // 渠道投递结论：成功/失败摘要始终写日志，出票通知期间再发汇总信号。
    void reportDelivery(const QString &channel, bool success, const QString &message);

    net::NetworkExecutor *m_executor = nullptr;
    ISupportService *m_support = nullptr;
    // 跨线程存活令牌：QPointer 的 guard 链表不是线程安全的，禁止在界面与网络
    // 线程之间拷贝/析构 QPointer 副本；析构本服务时置 false，网络侧执行前判活。
    net::AliveToken m_supportAlive = std::make_shared<std::atomic<bool>>(true);
    const ConfigData *m_config = nullptr;
    core::LogBus *m_log = nullptr;

    // 在途的邮件发送：每次发送一件独立的事，完成与超时各走同一条终止路径。
    app::MailRequestRegistry m_mailRequests;
    // 微信通知轮次：发送回执与状态回包都按这个号过滤，迟到回包不改本轮结论。
    quint64 m_wxRequestId = 0;
    // Webhook 通知轮次：同类过滤，避免测试发送与出票通知的回执互串。
    quint64 m_webhookRequestId = 0;
    // 出票通知投递窗口：仅此窗口内的渠道失败需要在主窗口横幅提示。
    bool m_ticketedDelivery = false;
    QTimer m_ticketedDeliveryTimer;
    // 本轮出票窗口内尚待收口的渠道：只认本轮已投递的渠道，避免测试发送
    // 失败误报成出票通知失败；两渠道都回执后即关窗，不再等 30s 兜底。
    QSet<QString> m_ticketedChannels;
};

} // namespace app

#endif // APP_UI_NOTIFICATIONSERVICE_H
