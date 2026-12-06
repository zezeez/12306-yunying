#include "app/services/notificationservice.h"

#include "core/config/appconfig.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include "lib/smtp/include/smtp.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/isupportservice.h"
#include "net/transport/networkexecutor.h"

#include <QTimer>

namespace app {

NotificationService::NotificationService(net::NetworkExecutor *executor,
                                         ISupportService *support,
                                         ConfigData *config, core::LogBus *log,
                                         QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_support(support)
    , m_config(config)
    , m_log(log)
{
    // 一次发送结束（每次发送只结束一次）：结论交给界面层，措辞也在这一层。
    connect(&m_mailRequests, &MailRequestRegistry::mailFinished, this,
            [this](quint64, bool success, const QString &error, const QString &errorDetail) {
                if (success) {
                    emit mailStatus(_("邮件通知发送成功"));
                } else {
                    // error 是给机器看的码（如 SMTP 的 "535"），errorDetail 才是
                    // 给人看的话（如"登录失败"）。给用户的提示以人话为主，
                    // 机器码只在有码没话时单独报，或作为补充附在后面。
                    QString reason;
                    if (!errorDetail.isEmpty()) {
                        reason = error.isEmpty()
                                     ? errorDetail
                                     : QStringLiteral("%1（错误码：%2）").arg(errorDetail, error);
                    } else {
                        reason = error;
                    }
                    emit mailStatus(_("邮件通知发送失败，错误详情%1").arg(reason));
                }
                if (!errorDetail.isEmpty()) {
                    // 显式走 this->：成员 log() 与日志总线类型同名，不加限定
                    // 会被解析成别处的 log，编译期只报 "not captured"。
                    this->log(errorDetail);
                }
            });
}

NotificationService::~NotificationService() = default;

void NotificationService::log(const QString &message)
{
    if (m_log) {
        m_log->post(message);
    }
}

void NotificationService::sendMail(const QString &content)
{
    if (!m_config->notifySetting.emailNotify.notifyEmailEnable) {
        return;
    }
    if (m_config->notifySetting.emailNotify.senderEmailAddress.isEmpty()
        || m_config->notifySetting.emailNotify.authCode.isEmpty()
        || m_config->notifySetting.emailNotify.receiverEmailAddress.isEmpty()
        || m_config->notifySetting.emailNotify.emailServer.isEmpty()) {
        log(_("邮件通知配置不完整，未发送"));
        return;
    }
    sendMailWork(content);
}

void NotificationService::sendTestMail()
{
    if (!m_config->notifySetting.emailNotify.notifyEmailEnable) {
        emit mailStatus(_("邮件通知未启用，请先启用"));
        return;
    }
    sendMail(_("这是一条来自云映的测试通知消息，如果您收到此消息，说明您已成功配置。"
               "若您未进行过相关操作可能是别人误填了您的邮箱地址，请忽略本消息"));
}

SimpleSmtpEmail *NotificationService::createSmtpSession()
{
    auto *smtp = new SimpleSmtpEmail(this);
    // 库的诊断（附件读不到等）接到同一条日志出口：不再只写 stderr。
    smtp->setDiagnosticSink([this](const QString &message) { log(message); });
    smtp->setHost(m_config->notifySetting.emailNotify.emailServer);
    smtp->setPort(static_cast<qint16>(m_config->notifySetting.emailNotify.emailPort));
    smtp->setSsl(m_config->notifySetting.emailNotify.enableSsl);
    return smtp;
}

void NotificationService::sendMailWork(const QString &content)
{
    // 每次发送一个独立的 SMTP 会话：会话是有状态的协议机，
    // 两个发送共用一个，等于让第二封走进第一封的半截协议里。
    SimpleSmtpEmail *smtp = createSmtpSession();
    if (!smtp) {
        emit mailStatus(_("邮件通知发送失败，SMTP 会话不可用"));
        return;
    }

    // 登记这次发送：它有自己的请求号、自己的定时器。
    const quint64 requestId = m_mailRequests.begin(smtp, app::kMailTimeoutMs);
    if (requestId == 0) {
        smtp->deleteLater();
        emit mailStatus(_("邮件通知发送失败，SMTP 会话不可用"));
        return;
    }

    // 完成与超时都汇到同一个终止入口：它按请求号找这一次发送，只生效一次。
    connect(smtp, &SmtpEmail::mailStateNotify, this,
            [this, requestId](MAILSTATE state, const QString& error, const QString& errorDetail)
            { m_mailRequests.finish(requestId, state == EMAILSUCCESS, error, errorDetail); });

    std::vector<std::string> cclist;
    std::vector<std::string> receivers;
    const auto &addresses = m_config->notifySetting.emailNotify.receiverEmailAddress;
    for (const QString &address : addresses) {
        receivers.push_back(address.toStdString());
    }
    smtp->sendEmail(m_config->notifySetting.emailNotify.senderEmailAddress.toStdString(),
                    m_config->notifySetting.emailNotify.authCode.toStdString(),
                    receivers, _("云映状态通知").toStdString(),
                    content.toStdString(), cclist, cclist);
}

void NotificationService::sendWxNotify(const QString &message)
{
    if (!m_config->notifySetting.wxNotify.enable
        || m_config->notifySetting.wxNotify.sendKey.isEmpty()) {
        return;
    }
    const QString key = m_config->notifySetting.wxNotify.sendKey;
    m_executor->post([support = m_support, key, message]() {
        support->sendWxNotify(key, message);
    });
}

void NotificationService::onWxNotifyReply(const core::WxNotifyReply &reply)
{
    if (reply.errorCode != 0) {
        const QString message = _("消息发送失败：") + reply.errorText;
        log(message);
        emit wxNotifyStatus(message);
        return;
    }
    const QString pushId = reply.pushId;
    const QString readKey = reply.readKey;
    QTimer::singleShot(3000, this, [this, pushId, readKey]() {
        m_executor->post([support = m_support, pushId, readKey]() {
            support->queryWxNotifyStatus(pushId, readKey);
        });
    });
}

void NotificationService::onWxNotifyStatus(const core::WxNotifyStatus &status)
{
    if (status.errorCode != 0) {
        const QString message = _("消息发送失败：") + status.errorText;
        log(message);
        emit wxNotifyStatus(message);
        return;
    }
    if (!status.hasStatus) {
        // 服务端没给状态内容：状态未知，不当成失败。
        return;
    }
    if (!status.statusParsed) {
        const QString message = _("无法获取发送状态：无效数据");
        log(message);
        emit wxNotifyStatus(message);
        return;
    }
    if (status.statusCode != 0) {
        if (!status.statusText.isEmpty()) {
            log(status.statusText);
            emit wxNotifyStatus(status.statusText);
        } else {
            const QString fallback = _("无法获取发送状态：未知错误");
            log(fallback);
            emit wxNotifyStatus(fallback);
        }
        return;
    }
    const QString message = _("微信通知消息发送成功");
    log(message);
    emit wxNotifyStatus(message);
}

} // namespace app
