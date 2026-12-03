#ifndef APP_UI_NOTIFICATIONSERVICE_H
#define APP_UI_NOTIFICATIONSERVICE_H

#include <QObject>
#include <QString>
#include <QVariantMap>

#include "lib/smtp/include/smtp.h"

class ConfigData;
class QTimer;
namespace core { class LogBus; }
namespace net { class NetworkExecutor; }
class ISupportService;

namespace app {

// 通知投递： SMTP 邮件与微信通知的发送、重试与状态回执。
//
// 它不属于任何对话框：订单结果先落到这里，SettingDialog 只负责编辑配置，
// 因此通知能否发出不再取决于设置页是否存活。
class NotificationService : public QObject
{
    Q_OBJECT
public:
    explicit NotificationService(net::NetworkExecutor *executor, ISupportService *support,
                                 ConfigData *config, core::LogBus *log,
                                 QObject *parent = nullptr);
    ~NotificationService() override;

public slots:
    void sendMail(const QString &content);
    void sendTestMail();
    void sendWxNotify(const QString &message);
    void onWxNotifyReply(const QVariantMap &data);
    void onWxNotifyStatus(const QVariantMap &data);

signals:
    void mailStatus(const QString &message);
    void wxNotifyStatus(const QString &message);

private:
    void sendMailWork(const QString &content);
    void log(const QString &message);

    net::NetworkExecutor *m_executor = nullptr;
    ISupportService *m_support = nullptr;
    ConfigData *m_config = nullptr;
    core::LogBus *m_log = nullptr;

    SimpleSmtpEmail *m_smtp = nullptr;
    QTimer *m_mailTimer = nullptr;
};

} // namespace app

#endif // APP_UI_NOTIFICATIONSERVICE_H
