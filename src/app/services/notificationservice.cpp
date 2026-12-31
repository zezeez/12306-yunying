#include "app/services/notificationservice.h"

#include "core/config/appconfig.h"
#include "core/domain/literals.h"
#include "core/domain/seat_type_catalog.h"
#include "core/log/log_bus.h"
#include "lib/smtp/include/smtp.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/isupportservice.h"
#include "net/transport/networkexecutor.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTimer>

namespace app {

NotificationService::NotificationService(net::NetworkExecutor *executor,
                                         ISupportService *support,
                                         const ConfigData *config, core::LogBus *log,
                                         QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_support(support)
    , m_config(config)
    , m_log(log)
{
    m_ticketedDeliveryTimer.setSingleShot(true);
    m_ticketedDeliveryTimer.setInterval(30 * 1000);
    connect(&m_ticketedDeliveryTimer, &QTimer::timeout, this,
            [this]() { m_ticketedDelivery = false; });

    // 一次发送结束（每次发送只结束一次）：结论交给界面层，措辞也在这一层。
    connect(&m_mailRequests, &MailRequestRegistry::mailFinished, this,
            [this](quint64, bool success, const QString &error, const QString &errorDetail) {
                const QString status = [&]() {
                    if (success) {
                        return QString(_("邮件通知发送成功"));
                    }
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
                    return QString(_("邮件通知发送失败，错误详情%1").arg(reason));
                }();
                emitMailStatus(success ? DeliveryState::Success : DeliveryState::Failure, status);
                // I82：成功/失败摘要始终写日志；出票通知期间再汇总给主窗口。
                reportDelivery(QStringLiteral("邮件"), success, status);
                if (!errorDetail.isEmpty()) {
                    // 显式走 this->：成员 log() 与日志总线类型同名，不加限定
                    // 会被解析成别处的 log，编译期只报 "not captured"。
                    this->log(errorDetail);
                }
            });
}

NotificationService::~NotificationService()
{
    // 先作废存活令牌：任何已排队但尚未执行的网络侧命令据此跳过。
    m_supportAlive->store(false, std::memory_order_release);
}

namespace {
// 模板里的每一项都来自值对象；客户端数据一律 toHtmlEscaped，
// 不让乘客姓名之类的字段把 HTML 表格撑破。
QString htmlCell(const QString &value)
{
    return QStringLiteral("<td>%1</td>").arg(value.toHtmlEscaped());
}

QString joinedSeatNames(const core::notify::TicketedNotice &notice)
{
    QStringList names;
    for (QChar code : notice.seatCodes) {
        names.append(core::SeatTypeCatalog::nameOfSubmitCode(code));
    }
    if (names.isEmpty()) {
        names.append(QCoreApplication::translate("NotificationService", "未知席别"));
    }
    return names.join(QStringLiteral("、"));
}

QString mailFooter()
{
    return QStringLiteral(
        "<p>%1 <a href=\"https://www.op9.top\">%2</a>%3"
        "<a href=\"https://www.op9.top\">%2</a>%4</p>"
        "</body></html>")
        .arg(QCoreApplication::translate(
                 "NotificationService",
                 "您收到此通知是因为您在"),
             QCoreApplication::translate("NotificationService", "云映程序"),
             QCoreApplication::translate(
                 "NotificationService",
                 "配置了此邮箱，如您未使用"),
             QCoreApplication::translate(
                 "NotificationService",
                 "进行过相关配置或未授权他人使用此邮箱，请忽略本邮件。"));
}
} // namespace

QString NotificationService::ticketedMessage(const core::notify::TicketedNotice &notice,
                                             bool activePay)
{
    if (notice.kind == core::notify::TicketedKind::Candidate) {
        // PAY-M4：无论 activePay 开关如何都保留支付截止提醒。此前开关为 true 时
        // 删掉提醒，但自动唤起支付可能失败/被静默吞掉（PAY-H1），用户既没看到
        // 支付页也没被提醒，候补单 30 分钟后自动取消。提醒是安全兜底，不该随
        // 「是否自动打开支付页」这一实时口径变化。activePay 参数保留仅为接口兼容。
        (void)activePay;
        return QCoreApplication::translate(
                   "NotificationService",
                   "候补订单提交成功，候补订单号：%1，为避免订单超时取消，请您尽快完成支付")
            .arg(notice.reserveNo);
    }
    return QCoreApplication::translate(
               "NotificationService",
               "%1 %2 %3 %4 %5 %6 %7 %8 订单出票成功! 为避免订单超时取消，请您尽快完成支付")
        .arg(notice.travelDate, notice.trainCode, notice.fromStationName, notice.toStationName,
             notice.fromTime, notice.toTime, notice.travelTime, joinedSeatNames(notice));
}

QString NotificationService::ticketedMailHtml(const core::notify::TicketedNotice &notice)
{
    const bool candidate = notice.kind == core::notify::TicketedKind::Candidate;
    // 邮件正文由邮件客户端渲染，不随客户端主题变化，保持固定配色。
    QString html = QStringLiteral(
        "<html><head><meta charset=\"UTF-8\"></head><body>"
        "<p>%1</p><br />"
        "<table border=\"1\" style=\"color: #8B1A1A; background-color: #FFFAFA; margin-left: 20px\">");
    if (candidate) {
        html += QCoreApplication::translate(
            "NotificationService",
            "恭喜您候补车票已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：");
        html += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td></tr>")
                    .arg(QCoreApplication::translate("NotificationService", "乘客"),
                         QCoreApplication::translate("NotificationService", "候补订单号"),
                         QCoreApplication::translate("NotificationService", "乘车日期"),
                         QCoreApplication::translate("NotificationService", "车次"),
                         QCoreApplication::translate("NotificationService", "席别"));
        const QString dates = notice.candidateDates.join(QStringLiteral("、"));
        const QString trains = notice.candidateTrains.join(QStringLiteral("、"));
        const QString seats = joinedSeatNames(notice);
        for (const QString &passenger : notice.passengers) {
            html += QStringLiteral("<tr>") + htmlCell(passenger) + htmlCell(notice.reserveNo)
                + htmlCell(dates) + htmlCell(trains) + htmlCell(seats) + QStringLiteral("</tr>");
        }
    } else {
        html += QCoreApplication::translate(
            "NotificationService",
            "恭喜您预订的车次已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：");
        html += QStringLiteral(
            "<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td><td>%7</td>"
            "<td>%8</td><td>%9</td><td>%10</td><td>%11</td><td>%12</td></tr>")
                    .arg(QCoreApplication::translate("NotificationService", "乘客"),
                         QCoreApplication::translate("NotificationService", "下单时间"),
                         QCoreApplication::translate("NotificationService", "乘车日期"),
                         QCoreApplication::translate("NotificationService", "车次"),
                         QCoreApplication::translate("NotificationService", "席别"),
                         QCoreApplication::translate("NotificationService", "始发站"),
                         QCoreApplication::translate("NotificationService", "终点站"),
                         QCoreApplication::translate("NotificationService", "出发站"),
                         QCoreApplication::translate("NotificationService", "到达站"),
                         QCoreApplication::translate("NotificationService", "出发时间"),
                         QCoreApplication::translate("NotificationService", "到达时间"),
                         QCoreApplication::translate("NotificationService", "历时"));
        const QString issuedAt = notice.issuedAt.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"));
        for (int i = 0; i < notice.passengers.size(); ++i) {
            const QString seat = i < notice.seatCodes.size()
                                     ? core::SeatTypeCatalog::nameOfSubmitCode(notice.seatCodes[i])
                                     : joinedSeatNames(notice);
            html += QStringLiteral("<tr>") + htmlCell(notice.passengers[i]) + htmlCell(issuedAt)
                + htmlCell(notice.travelDate) + htmlCell(notice.trainCode) + htmlCell(seat)
                + htmlCell(notice.startStationName) + htmlCell(notice.endStationName)
                + htmlCell(notice.fromStationName) + htmlCell(notice.toStationName)
                + htmlCell(notice.fromTime) + htmlCell(notice.toTime)
                + htmlCell(notice.travelTime) + QStringLiteral("</tr>");
        }
    }
    html += QStringLiteral("</table>") + mailFooter();
    return html;
}

void NotificationService::sendTicketedNotification(const core::notify::TicketedNotice &notice)
{
    // I82：打开出票通知投递窗口，渠道结果才能汇总到主窗口成功横幅。
    // 30s 兜底关闭窗口，避免某渠道回执丢失后影响后续测试发送。
    const bool wxEnabled = m_config->notifySetting.wxNotify.enable
        && !m_config->notifySetting.wxNotify.sendKey.isEmpty();
    const bool mailEnabled = m_config->notifySetting.emailNotify.notifyEmailEnable;
    // M11：只把「已启用」的渠道纳入投递窗口；未启用渠道不报「发送失败」，
    // 而以中性提示引导去设置。
    m_ticketedDelivery = wxEnabled || mailEnabled;
    m_ticketedChannels.clear();
    if (wxEnabled) {
        m_ticketedChannels.insert(QStringLiteral("微信"));
    }
    if (mailEnabled) {
        m_ticketedChannels.insert(QStringLiteral("邮件"));
    }
    if (!wxEnabled) {
        emit deliveryChannelDisabled(QStringLiteral("微信"),
                                     _("微信通知未启用"), true);
    }
    if (!mailEnabled) {
        emit deliveryChannelDisabled(QStringLiteral("邮件"),
                                     _("邮件通知未启用"), true);
    }
    if (m_ticketedDelivery) {
        m_ticketedDeliveryTimer.start();
    }
    // 文案在这里生成：net 只交出事实，模板与渠道切换不影响协议层。
    sendWxNotify(ticketedMessage(notice, m_config->paySetting.activePay));
    sendMail(ticketedMailHtml(notice));
}

void NotificationService::log(const QString &message)
{
    if (m_log) {
        m_log->post(message);
    }
}

void NotificationService::emitMailStatus(DeliveryState state, const QString &message)
{
    emit mailStatus(message);
    emit mailResult(state, message);
}

void NotificationService::reportDelivery(const QString &channel, bool success,
                                         const QString &message)
{
    // 摘要始终落日志（成功/失败都留痕），级别与事实一致。
    if (m_log) {
        m_log->post(QStringLiteral("[%1] %2").arg(channel, message),
                    success ? core::LogBus::LevelInfo : core::LogBus::LevelError);
    }
    // 只汇总本轮出票窗口实际发起且尚未收口的渠道；窗口内测试发送不再被误报。
    if (m_ticketedDelivery && m_ticketedChannels.remove(channel) > 0) {
        emit deliveryResult(channel, success, message, true);
        if (m_ticketedChannels.isEmpty()) {
            m_ticketedDelivery = false;
            m_ticketedDeliveryTimer.stop();
        }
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
        const QString reason = _("邮件通知配置不完整，未发送：请检查发件人、授权码、收件人与SMTP服务器");
        emitMailStatus(DeliveryState::Failure, reason);
        reportDelivery(QStringLiteral("邮件"), false, reason);
        return;
    }
    sendMailWork(content);
}

void NotificationService::sendTestMail()
{
    if (!m_config->notifySetting.emailNotify.notifyEmailEnable) {
        emitMailStatus(DeliveryState::Failure, _("邮件通知未启用，请先启用"));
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
        const QString reason = _("邮件通知发送失败，SMTP 会话不可用");
        emitMailStatus(DeliveryState::Failure, reason);
        reportDelivery(QStringLiteral("邮件"), false, reason);
        return;
    }

    // 登记这次发送：它有自己的请求号、自己的定时器。
    const quint64 requestId = m_mailRequests.begin(smtp, app::kMailTimeoutMs);
    if (requestId == 0) {
        smtp->deleteLater();
        const QString reason = _("邮件通知发送失败，SMTP 会话不可用");
        emitMailStatus(DeliveryState::Failure, reason);
        reportDelivery(QStringLiteral("邮件"), false, reason);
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
    if (!m_config->notifySetting.wxNotify.enable) {
        const QString reason = _("微信通知未启用，请先在设置中启用");
        emit wxNotifyStatus(reason);
        reportDelivery(QStringLiteral("微信"), false, reason);
        return;
    }
    if (m_config->notifySetting.wxNotify.sendKey.isEmpty()) {
        const QString reason = _("未填写 SendKey，无法发送微信通知");
        emit wxNotifyStatus(reason);
        reportDelivery(QStringLiteral("微信"), false, reason);
        return;
    }
    const QString key = m_config->notifySetting.wxNotify.sendKey;
    const quint64 requestId = ++m_wxRequestId;
    ISupportService *support = m_support;
    const net::AliveToken alive = m_supportAlive;
    m_executor->post([alive, support, key, message, requestId]() {
        // 网络栈可能先于任务执行被拆掉：存活令牌在网络线程判活后才发命令。
        if (alive->load(std::memory_order_acquire)) {
            support->sendWxNotify(key, message, requestId);
        }
    });
}

void NotificationService::onWxNotifyReply(const core::WxNotifyReply &reply)
{
    if (reply.requestId != m_wxRequestId) {
        return;
    }
    if (reply.errorCode != 0) {
        const QString message = _("消息发送失败：") + reply.errorText;
        emit wxNotifyStatus(message);
        reportDelivery(QStringLiteral("微信"), false, message);
        return;
    }
    const QString pushId = reply.pushId;
    const QString readKey = reply.readKey;
    const quint64 requestId = reply.requestId;
    ISupportService *support = m_support;
    const net::AliveToken alive = m_supportAlive;
    QTimer::singleShot(3000, this, [this, alive, support, pushId, readKey, requestId]() {
        m_executor->post([alive, support, pushId, readKey, requestId]() {
            if (alive->load(std::memory_order_acquire)) {
                support->queryWxNotifyStatus(pushId, readKey, requestId);
            }
        });
    });
}

void NotificationService::onWxNotifyStatus(const core::WxNotifyStatus &status)
{
    if (status.requestId != m_wxRequestId) {
        return;
    }
    if (status.errorCode != 0) {
        const QString message = _("消息发送失败：") + status.errorText;
        emit wxNotifyStatus(message);
        reportDelivery(QStringLiteral("微信"), false, message);
        return;
    }
    if (!status.hasStatus) {
        // 服务端没给状态内容：状态未知，不当成失败，但也不能静默返回——
        // 界面测试按钮在等回执，必须给出“已提交未确认”的可见状态并释放按钮（M26）。
        const QString message = _("已提交，未能确认送达状态");
        emit wxNotifyStatus(message);
        reportDelivery(QStringLiteral("微信"), false, message);
        return;
    }
    if (!status.statusParsed) {
        const QString message = _("无法获取发送状态：无效数据");
        emit wxNotifyStatus(message);
        reportDelivery(QStringLiteral("微信"), false, message);
        return;
    }
    if (status.statusCode != 0) {
        if (!status.statusText.isEmpty()) {
            emit wxNotifyStatus(status.statusText);
            reportDelivery(QStringLiteral("微信"), false, status.statusText);
        } else {
            const QString fallback = _("无法获取发送状态：未知错误");
            emit wxNotifyStatus(fallback);
            reportDelivery(QStringLiteral("微信"), false, fallback);
        }
        return;
    }
    const QString message = _("微信通知消息发送成功");
    emit wxNotifyStatus(message);
    reportDelivery(QStringLiteral("微信"), true, message);
}

} // namespace app
