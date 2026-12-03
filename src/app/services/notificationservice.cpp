#include "app/services/notificationservice.h"

#include "core/config/appconfig.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/isupportservice.h"
#include "net/transport/networkexecutor.h"

#include <QJsonDocument>
#include <QJsonParseError>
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

void NotificationService::sendMailWork(const QString &content)
{
    if (!m_smtp) {
        m_smtp = new SimpleSmtpEmail(this);
        m_smtp->setHost(m_config->notifySetting.emailNotify.emailServer);
        m_smtp->setPort(m_config->notifySetting.emailNotify.emailPort);
        m_smtp->setSsl(m_config->notifySetting.emailNotify.enableSsl);
        connect(m_smtp, &SmtpEmail::mailStateNotify, this,
                [this](enum MAILSTATE state, QString error, QString errorDetail) {
                    if (state == EMAILSUCCESS) {
                        emit mailStatus(_("邮件通知发送成功"));
                    } else {
                        emit mailStatus(_("邮件通知发送失败，错误详情%1").arg(error));
                    }
                    if (!errorDetail.isEmpty()) {
                        log(errorDetail);
                    }
                    if (m_mailTimer) {
                        m_mailTimer->stop();
                        m_mailTimer->deleteLater();
                        m_mailTimer = nullptr;
                    }
                    m_smtp->deleteLater();
                    m_smtp = nullptr;
                });
    }
    if (!m_mailTimer) {
        m_mailTimer = new QTimer(this);
        m_mailTimer->setInterval(15 * 1000);
        connect(m_mailTimer, &QTimer::timeout, this, [this]() {
            emit mailStatus(_("邮件通知发送失败，请求超时"));
            if (m_smtp) {
                m_smtp->disconnect();
                m_smtp->deleteLater();
                m_smtp = nullptr;
            }
            m_mailTimer->stop();
            m_mailTimer->deleteLater();
            m_mailTimer = nullptr;
        });
        m_mailTimer->start();
    }

    std::vector<std::string> cclist;
    std::vector<std::string> receivers;
    for (const QString &address : m_config->notifySetting.emailNotify.receiverEmailAddress) {
        receivers.push_back(address.toStdString());
    }
    m_smtp->sendEmail(m_config->notifySetting.emailNotify.senderEmailAddress.toStdString(),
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

void NotificationService::onWxNotifyReply(const QVariantMap &data)
{
    QVariantMap body = data[_("data")].toMap();
    const int errNum = body[_("errno")].toInt();
    if (errNum != 0) {
        const QString message = _("消息发送失败：") + body[_("error")].toString();
        log(message);
        emit wxNotifyStatus(message);
        return;
    }
    const QString pushId = body[_("pushid")].toString();
    const QString readKey = body[_("readkey")].toString();
    QTimer::singleShot(3000, this, [this, pushId, readKey]() {
        m_executor->post([support = m_support, pushId, readKey]() {
            support->queryWxNotifyStatus(pushId, readKey);
        });
    });
}

void NotificationService::onWxNotifyStatus(const QVariantMap &data)
{
    QVariantMap body = data[_("data")].toMap();
    const int errNum = body[_("errno")].toInt();
    if (errNum != 0) {
        const QString message = _("消息发送失败：") + body[_("error")].toString();
        log(message);
        emit wxNotifyStatus(message);
        return;
    }
    const QByteArray wxStatus = body[_("wxstatus")].toByteArray();
    if (wxStatus.isEmpty()) {
        return;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(wxStatus, &error);
    if (error.error != QJsonParseError::NoError || doc.isNull()) {
        const QString message = _("无法获取发送状态：无效数据");
        log(message);
        emit wxNotifyStatus(message);
        return;
    }
    const QVariantMap wxData = doc.toVariant().toMap();
    if (wxData[_("errcode")].toInt() != 0) {
        const QString message = wxData[_("errmsg")].toString();
        if (!message.isEmpty()) {
            log(message);
            emit wxNotifyStatus(message);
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
