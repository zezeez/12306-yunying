#include <QtTest>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QTimer>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalSpy>
#include <QStringList>
#include <QTabWidget>
#include <QListWidget>
#include <QVector>

#include "app/services/mailrequestregistry.h"
#include "app/services/notificationservice.h"
#include "app/views/dialogs/settingdialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/log/log_bus.h"
#include "core/protocol/webhook.h"
#include "net/contracts/isupportservice.h"
#include "net/transport/networkexecutor.h"

#include "lib/smtp/include/smtp.h"

// 假会话：不连任何服务器，只记录自己被调用了几次，并可手动报告结果。
class FakeSmtp : public SimpleSmtpEmail
{
public:
    explicit FakeSmtp(QObject *parent = nullptr) : SimpleSmtpEmail(parent) {}

    int sendEmail(const std::string &, const std::string &, const std::vector<std::string> &,
                  const std::string &, const std::string &, const std::vector<std::string> &,
                  const std::vector<std::string> &) override
    {
        ++sendCount;
        return 0;
    }

    // 手动报告一次结果，模拟服务器那边的回执。
    void report(MAILSTATE state, const QString &error = QString(),
                const QString &detail = QString())
    {
        emit mailStateNotify(state, error, detail);
    }

    int sendCount = 0;
};

// 记录 Webhook 调用的支撑服务替身：测试不触网，只核对命令参数与请求号。
class RecordingSupportService : public ISupportService
{
public:
    struct WebhookCall
    {
        QString url;
        QByteArray payload;
        quint64 requestId = 0;
    };

    void checkUpdate() override {}
    void downloadFile(const QString &, quint64) override {}
    void cancelDownload() override {}
    void sendWxNotify(const QString &, const QString &, quint64) override {}
    void queryWxNotifyStatus(const QString &, const QString &, quint64) override {}
    void sendWebhook(const QString &url, const QByteArray &payload, quint64 requestId) override
    {
        webhookCalls.append(WebhookCall{url, payload, requestId});
    }

    QList<WebhookCall> webhookCalls;
};

// 把真实会话换掉：这样测试不用真的连任何服务器。
class TestNotificationService : public app::NotificationService
{
public:
    using app::NotificationService::NotificationService;

    QList<FakeSmtp *> sessions;

protected:
    SimpleSmtpEmail *createSmtpSession() override
    {
        auto *smtp = new FakeSmtp(this);
        sessions.append(smtp);
        return smtp;
    }
};

// 邮件发送的会话管理。
//
// 失效场景：只有一份 SMTP 会话和一份定时器：第二封撞上第一封还在发的时候，
// 会复用同一个会话（协议机正走在半路）并共用一个定时器——第二封被写坏，
// 先发那封的定时器还会把后发的一起掐掉。
class MailRequestTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void eachRequestGetsItsOwnSessionAndTimer();
    void finishIsIdempotent();
    void timeoutEndsTheRequest();
    void lateCompletionAfterTimeoutIsIgnored();
    void finishingOneRequestLeavesOthersAlone();

    void eachSendGetsItsOwnSession();
    void successIsReportedOnce();
    void failureIsReportedOnce();
    void incompleteConfigurationSendsNothing();

    // net 只给事实：文案与 HTML 由 app 层生成，且不启动网络栈即可测试。
    void ticketedMessageIsRenderedInAppLayer();
    void ticketedMailHtmlEscapesClientData();

    // Webhook：载荷格式、URL 校验、请求号关联与设置页接线。
    void webhookPayloadMatchesSelectedFormat();
    void webhookUrlValidationRejectsNonHttp();
    void webhookSendAndReplyAreCorrelated();
    void webhookSettingsPageValidatesAndWiresTest();

    // 真实 SettingDialog 构建与非空 NotificationService 信号接线测试。
    void settingDialogBuildsAllPagesAndSyncsCategory();
    void settingDialogWireServiceEventsDeliversServiceSignals();
    void cdnNodeDirtyHighlightAndCloseReminderAreConsistent();

private:
    // 一个不会连服务器的会话：只用来占住会话指针。
    SimpleSmtpEmail *makeSession();

    // 一份配置齐全的邮件配置夹具。
    static ConfigData makeConfig();
};

void MailRequestTest::initTestCase()
{
    QVERIFY(true);
}

SimpleSmtpEmail *MailRequestTest::makeSession()
{
    return new SimpleSmtpEmail(this);
}

ConfigData MailRequestTest::makeConfig()
{
    ConfigData config;
    config.notifySetting.emailNotify.notifyEmailEnable = true;
    config.notifySetting.emailNotify.senderEmailAddress = QStringLiteral("sender@example.com");
    config.notifySetting.emailNotify.authCode = QStringLiteral("auth-code");
    config.notifySetting.emailNotify.receiverEmailAddress =
        QVector<QString>{QStringLiteral("to@example.com")};
    config.notifySetting.emailNotify.emailServer = QStringLiteral("smtp.example.com");
    config.notifySetting.emailNotify.emailPort = 465;
    config.notifySetting.emailNotify.enableSsl = true;
    return config;
}

// 每次登记都有自己的一份记录：会话与定时器都不共用。
void MailRequestTest::eachRequestGetsItsOwnSessionAndTimer()
{
    app::MailRequestRegistry registry;

    SimpleSmtpEmail *first = makeSession();
    SimpleSmtpEmail *second = makeSession();
    const quint64 a = registry.begin(first, 60000);
    const quint64 b = registry.begin(second, 60000);

    QVERIFY(a != 0);
    QVERIFY(b != 0);
    QVERIFY(a != b);
    QCOMPARE(registry.inFlight(), 2);
}

// 终止只生效一次：第二次调用必须被忽略，不能再发一次"结束"信号。
void MailRequestTest::finishIsIdempotent()
{
    app::MailRequestRegistry registry;
    QSignalSpy spy(&registry, &app::MailRequestRegistry::mailFinished);

    const quint64 id = registry.begin(makeSession(), 60000);
    QVERIFY(registry.finish(id, true, QString(), QString()));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(registry.inFlight(), 0);

    // 再来一次：已经结束了，必须被忽略。
    QVERIFY(!registry.finish(id, true, QString(), QString()));
    QCOMPARE(spy.count(), 1);
}

// 超时也要结束这次发送——走的是同一个终止入口。
void MailRequestTest::timeoutEndsTheRequest()
{
    app::MailRequestRegistry registry;
    QSignalSpy spy(&registry, &app::MailRequestRegistry::mailFinished);

    const quint64 id = registry.begin(makeSession(), 30);
    QVERIFY(id != 0);

    // 等定时器到点。
    QTest::qWait(300);

    QCOMPARE(spy.count(), 1);
    QCOMPARE(registry.inFlight(), 0);
    const bool success = spy.at(0).at(1).toBool();
    QVERIFY(!success);
}

// 超时之后才到的完成通知：必须被忽略，不能把"已超时"改写成"成功"。
void MailRequestTest::lateCompletionAfterTimeoutIsIgnored()
{
    app::MailRequestRegistry registry;
    QSignalSpy spy(&registry, &app::MailRequestRegistry::mailFinished);

    const quint64 id = registry.begin(makeSession(), 30);
    QTest::qWait(300);
    QCOMPARE(spy.count(), 1);

    // 迟到的完成通知。
    QVERIFY(!registry.finish(id, true, QString(), QString()));
    QCOMPARE(spy.count(), 1);
}

// 结束其中一次发送，不影响另一次：请求号把它们隔开了。
void MailRequestTest::finishingOneRequestLeavesOthersAlone()
{
    app::MailRequestRegistry registry;
    QSignalSpy spy(&registry, &app::MailRequestRegistry::mailFinished);

    const quint64 a = registry.begin(makeSession(), 60000);
    const quint64 b = registry.begin(makeSession(), 60000);

    QVERIFY(registry.finish(a, true, QString(), QString()));
    QCOMPARE(registry.inFlight(), 1);
    QCOMPARE(spy.count(), 1);

    // 第二封还在途：它自己的完成通知仍然算数。
    QVERIFY(registry.finish(b, true, QString(), QString()));
    QCOMPARE(registry.inFlight(), 0);
    QCOMPARE(spy.count(), 2);
}

// 两次发送必须是两个会话：复用同一个会话等于让第二封走进第一封的半截协议里。
void MailRequestTest::eachSendGetsItsOwnSession()
{
    ConfigData config = makeConfig();
    core::LogBus log;
    TestNotificationService service(nullptr, nullptr, &config, &log);

    service.sendMail(QStringLiteral("第一封"));
    service.sendMail(QStringLiteral("第二封"));

    QCOMPARE(service.sessions.size(), 2);
    QVERIFY(service.sessions.at(0) != service.sessions.at(1));
    // 每封各发一次：不复用会话，也就不存在"第二次写进第一次的会话"的可能。
    QCOMPARE(service.sessions.at(0)->sendCount, 1);
    QCOMPARE(service.sessions.at(1)->sendCount, 1);
}

void MailRequestTest::successIsReportedOnce()
{
    ConfigData config = makeConfig();
    core::LogBus log;
    TestNotificationService service(nullptr, nullptr, &config, &log);
    QSignalSpy spy(&service, &app::NotificationService::mailStatus);

    service.sendMail(QStringLiteral("一封"));
    service.sessions.at(0)->report(EMAILSUCCESS);

    QCOMPARE(spy.count(), 1);
    // 重复报告：会话已经有结论，不能再报第二次。
    service.sessions.at(0)->report(EMAILSUCCESS);
    QCOMPARE(spy.count(), 1);
}

void MailRequestTest::failureIsReportedOnce()
{
    ConfigData config = makeConfig();
    core::LogBus log;
    TestNotificationService service(nullptr, nullptr, &config, &log);
    QSignalSpy spy(&service, &app::NotificationService::mailStatus);

    service.sendMail(QStringLiteral("一封"));
    service.sessions.at(0)->report(EMAILFAILED, QStringLiteral("535"),
                                   QStringLiteral("登录失败"));

    QCOMPARE(spy.count(), 1);
    QVERIFY(spy.at(0).at(0).toString().contains(QStringLiteral("登录失败")));

    service.sessions.at(0)->report(EMAILFAILED, QStringLiteral("535"),
                                   QStringLiteral("登录失败"));
    QCOMPARE(spy.count(), 1);
}

// 配置不全时不该发出任何邮件：连会话都不该建。
void MailRequestTest::incompleteConfigurationSendsNothing()
{
    ConfigData config = makeConfig();
    config.notifySetting.emailNotify.authCode.clear();
    core::LogBus log;
    TestNotificationService service(nullptr, nullptr, &config, &log);

    service.sendMail(QStringLiteral("一封"));

    QCOMPARE(service.sessions.size(), 0);
}

void MailRequestTest::ticketedMessageIsRenderedInAppLayer()
{
    core::notify::TicketedNotice notice;
    notice.kind = core::notify::TicketedKind::Order;
    notice.travelDate = QStringLiteral("2026-12-08");
    notice.trainCode = QStringLiteral("G123");
    notice.fromStationName = QStringLiteral("北京南");
    notice.toStationName = QStringLiteral("上海虹桥");
    notice.fromTime = QStringLiteral("08:00");
    notice.toTime = QStringLiteral("12:30");
    notice.travelTime = QStringLiteral("4小时30分");
    notice.passengers.append(QStringLiteral("张三"));
    notice.seatCodes.append(QLatin1Char('M'));

    const QString message = app::NotificationService::ticketedMessage(notice, false);
    QVERIFY(message.contains(QStringLiteral("G123")));
    QVERIFY(message.contains(QStringLiteral("北京南")));
    QVERIFY(message.contains(QStringLiteral("订单出票成功")));
    QVERIFY(message.contains(QStringLiteral("尽快完成支付")));

    notice.kind = core::notify::TicketedKind::Candidate;
    notice.reserveNo = QStringLiteral("CB20261208");
    const QString candidateMessage = app::NotificationService::ticketedMessage(notice, false);
    QVERIFY(candidateMessage.contains(QStringLiteral("CB20261208")));
    QVERIFY(candidateMessage.contains(QStringLiteral("候补订单提交成功")));
    // activePay 只影响是否自动打开支付页，不代表支付一定完成（页面可能
    // 打开失败）；候补通知无论开关状态都必须保留支付截止提醒，否则用户无感知。
    QVERIFY(app::NotificationService::ticketedMessage(notice, true)
                .contains(QStringLiteral("尽快完成支付")));
}

void MailRequestTest::ticketedMailHtmlEscapesClientData()
{
    core::notify::TicketedNotice notice;
    notice.kind = core::notify::TicketedKind::Order;
    notice.issuedAt = QDateTime::currentDateTime();
    notice.trainCode = QStringLiteral("G123");
    notice.passengers.append(QStringLiteral("<script>alert(1)</script>"));
    notice.seatCodes.append(QLatin1Char('M'));

    const QString html = app::NotificationService::ticketedMailHtml(notice);
    QVERIFY(html.startsWith(QStringLiteral("<html>")));
    QVERIFY(html.contains(QStringLiteral("出票成功")));
    QVERIFY(html.contains(QStringLiteral("G123")));
    QVERIFY(html.contains(QStringLiteral("<table")));
    QVERIFY(html.contains(QStringLiteral("&lt;script&gt;")));
    QVERIFY(!html.contains(QStringLiteral("<script>alert(1)</script>")));

    // 候补分支单列：候补单号与候选车次都来自值对象，不在 net 拼字符串。
    notice.kind = core::notify::TicketedKind::Candidate;
    notice.reserveNo = QStringLiteral("CB20261208");
    notice.candidateTrains.append(QStringLiteral("G456"));
    const QString candidateHtml = app::NotificationService::ticketedMailHtml(notice);
    QVERIFY(candidateHtml.contains(QStringLiteral("CB20261208")));
    QVERIFY(candidateHtml.contains(QStringLiteral("G456")));
    QVERIFY(candidateHtml.contains(QStringLiteral("候补车票")));
}

namespace {
QLabel *statusLabelInTab(QTabWidget *tabs, const QString &tabTextPart);
}

void MailRequestTest::webhookPayloadMatchesSelectedFormat()
{
    const QString message = QStringLiteral("出票成功 \"G123\"");
    {
        const QJsonDocument doc = QJsonDocument::fromJson(
            app::NotificationService::webhookPayload(message, QStringLiteral("generic")));
        QVERIFY(doc.isObject());
        QCOMPARE(doc.object().value(QStringLiteral("content")).toString(), message);
        QCOMPARE(doc.object().value(QStringLiteral("title")).toString(),
                 QStringLiteral("云映状态通知"));
        QVERIFY(!doc.object().contains(QStringLiteral("msgtype")));
    }
    {
        // 企业微信 / 钉钉：msgtype=text + text.content；JSON 转义由 QJsonDocument 完成。
        const QJsonDocument doc = QJsonDocument::fromJson(
            app::NotificationService::webhookPayload(message, QStringLiteral("wecom")));
        QCOMPARE(doc.object().value(QStringLiteral("msgtype")).toString(),
                 QStringLiteral("text"));
        QCOMPARE(doc.object().value(QStringLiteral("text")).toObject()
                     .value(QStringLiteral("content")).toString(), message);
    }
    {
        // 飞书：msg_type=text + content.text。
        const QJsonDocument doc = QJsonDocument::fromJson(
            app::NotificationService::webhookPayload(message, QStringLiteral("feishu")));
        QCOMPARE(doc.object().value(QStringLiteral("msg_type")).toString(),
                 QStringLiteral("text"));
        QCOMPARE(doc.object().value(QStringLiteral("content")).toObject()
                     .value(QStringLiteral("text")).toString(), message);
    }
    {
        // 未知格式回退到通用 JSON，不产生空载荷。
        const QJsonDocument doc = QJsonDocument::fromJson(
            app::NotificationService::webhookPayload(message, QStringLiteral("unknown")));
        QVERIFY(doc.object().contains(QStringLiteral("content")));
    }
}

void MailRequestTest::webhookUrlValidationRejectsNonHttp()
{
    QVERIFY(app::NotificationService::isValidWebhookUrl(QStringLiteral("https://example.com/hook")));
    QVERIFY(app::NotificationService::isValidWebhookUrl(
        QStringLiteral("http://127.0.0.1:9000/notify?key=abc")));
    QVERIFY(!app::NotificationService::isValidWebhookUrl(QString()));
    QVERIFY(!app::NotificationService::isValidWebhookUrl(QStringLiteral("example.com/hook")));
    QVERIFY(!app::NotificationService::isValidWebhookUrl(QStringLiteral("ftp://example.com/hook")));
    QVERIFY(!app::NotificationService::isValidWebhookUrl(QStringLiteral("https://")));
}

void MailRequestTest::webhookSendAndReplyAreCorrelated()
{
    ConfigData config;
    core::LogBus log;
    net::NetworkExecutor executor;
    RecordingSupportService support;
    app::NotificationService service(&executor, &support, &config, &log);
    QSignalSpy statusSpy(&service, &app::NotificationService::webhookStatus);

    // 未启用：不发网络命令，只回报未启用。
    service.sendWebhook(QStringLiteral("hello"));
    QCOMPARE(support.webhookCalls.size(), 0);
    QCOMPARE(statusSpy.count(), 1);
    QVERIFY(statusSpy.at(0).at(0).toString().contains(QStringLiteral("未启用")));

    config.notifySetting.webhookNotify.enable = true;
    config.notifySetting.webhookNotify.url = QStringLiteral("https://example.com/hook?key=token");
    config.notifySetting.webhookNotify.format = QStringLiteral("wecom");
    service.sendWebhook(QStringLiteral("hello"));
    QCOMPARE(support.webhookCalls.size(), 1);
    const RecordingSupportService::WebhookCall first = support.webhookCalls.at(0);
    QCOMPARE(first.url, config.notifySetting.webhookNotify.url);
    QVERIFY(first.payload.contains("msgtype"));
    QVERIFY(first.payload.contains("hello"));
    QVERIFY(first.requestId != 0);

    // 旧请求号（或 0）的回包不得改本轮结论。
    core::WebhookReply stale;
    stale.requestId = first.requestId + 1;
    stale.ok = true;
    service.onWebhookReply(stale);
    core::WebhookReply zero;
    zero.ok = true;
    service.onWebhookReply(zero);
    QCOMPARE(statusSpy.count(), 1);

    core::WebhookReply ok;
    ok.requestId = first.requestId;
    ok.ok = true;
    ok.httpStatus = 200;
    service.onWebhookReply(ok);
    QCOMPARE(statusSpy.count(), 2);
    QVERIFY(statusSpy.at(1).at(0).toString().contains(QStringLiteral("成功")));

    // HTTP 非 2xx：失败文案带回状态码。
    service.sendWebhook(QStringLiteral("second"));
    QCOMPARE(support.webhookCalls.size(), 2);
    core::WebhookReply fail;
    fail.requestId = support.webhookCalls.at(1).requestId;
    fail.ok = false;
    fail.httpStatus = 500;
    service.onWebhookReply(fail);
    QCOMPARE(statusSpy.count(), 3);
    QVERIFY(statusSpy.at(2).at(0).toString().contains(QStringLiteral("HTTP 500")));
}

void MailRequestTest::webhookSettingsPageValidatesAndWiresTest()
{
    ConfigData config;
    config.notifySetting.webhookNotify.enable = true;
    config.notifySetting.webhookNotify.keepUrl = true;
    config.notifySetting.webhookNotify.url = QStringLiteral("https://example.com/hook");
    config.notifySetting.webhookNotify.format = QStringLiteral("feishu");

    core::ConfigService settings;
    settings.setValue(core::kSettingsDialogTabIndex, 0);
    settings.setValue(core::kWebhookNotifyEnable, true);
    settings.setValue(core::kWebhookNotifyKeepUrl, true);
    settings.setValue(core::kWebhookNotifyUrl, config.notifySetting.webhookNotify.url);
    settings.setValue(core::kWebhookNotifyFormat, config.notifySetting.webhookNotify.format);
    qDebug() << "[dbg] after write: enable=" << settings.value(core::kWebhookNotifyEnable)
             << "contains=" << settings.contains(core::kWebhookNotifyEnable);

    core::LogBus log;
    net::NetworkExecutor executor;
    RecordingSupportService support;
    app::NotificationService notifications(&executor, &support, &config, &log);

    SettingDialog dialog(&notifications, &config, settings);
    dialog.setUp();
    dialog.wireServiceEvents();

    QTabWidget *tabs = dialog.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
    QVERIFY(tabs != nullptr);
    QLabel *status = statusLabelInTab(tabs, QStringLiteral("Webhook"));
    QLineEdit *urlEdit = dialog.findChild<QLineEdit *>(QStringLiteral("webhookUrlEdit"));
    QComboBox *formatCombo = dialog.findChild<QComboBox *>(QStringLiteral("webhookFormatCombo"));
    QPushButton *testPb = dialog.findChild<QPushButton *>(QStringLiteral("webhookTestButton"));
    QCheckBox *enableCb = dialog.findChild<QCheckBox *>(QStringLiteral("webhookEnableCheckBox"));
    QVERIFY(status != nullptr && urlEdit != nullptr && formatCombo != nullptr);
    QVERIFY(testPb != nullptr && enableCb != nullptr);
    QVERIFY2(enableCb->isChecked(),
             qPrintable(QStringLiteral("afterWrite enable=%1 contains=%2 | pageInit enable=%3 checked=%4")
                            .arg(settings.value(core::kWebhookNotifyEnable).toString(),
                                 settings.contains(core::kWebhookNotifyEnable)
                                     ? QStringLiteral("1")
                                     : QStringLiteral("0"),
                                 settings.value(core::kWebhookNotifyEnable).toString(),
                                 enableCb->isChecked() ? QStringLiteral("1")
                                                       : QStringLiteral("0"))));
    QCOMPARE(urlEdit->text(), QStringLiteral("https://example.com/hook"));
    QCOMPARE(urlEdit->echoMode(), QLineEdit::Password);
    QCOMPARE(formatCombo->currentData().toString(), QStringLiteral("feishu"));

    // 空地址拦截：不触发网络命令，状态给出明确错误。
    urlEdit->clear();
    testPb->click();
    QCOMPARE(support.webhookCalls.size(), 0);
    QVERIFY(status->text().contains(QStringLiteral("请先填写")));

    // 非 http/https 地址拦截。
    urlEdit->setText(QStringLiteral("ftp://example.com/hook"));
    testPb->click();
    QCOMPARE(support.webhookCalls.size(), 0);
    QVERIFY(status->text().contains(QStringLiteral("格式不正确")));

    // 合法地址：按当前格式（飞书）发出测试请求。
    // 页面点击时经 ConfigService::setValue 同步的是全局活模型；本用例的
    // NotificationService 持有局部模型，这里手动同步，等价于生产中两者同源。
    const QString hookUrl = QStringLiteral("https://example.com/hook2");
    urlEdit->setText(hookUrl);
    config.notifySetting.webhookNotify.url = hookUrl;
    testPb->click();
    QCOMPARE(support.webhookCalls.size(), 1);
    const RecordingSupportService::WebhookCall call = support.webhookCalls.at(0);
    QCOMPARE(call.url, QStringLiteral("https://example.com/hook2"));
    QVERIFY(call.payload.contains("msg_type"));

    // 回执到达设置页：显示成功并恢复测试按钮。
    core::WebhookReply reply;
    reply.requestId = call.requestId;
    reply.ok = true;
    reply.httpStatus = 200;
    notifications.onWebhookReply(reply);
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("Webhook 通知发送成功"), 3000);
    QCOMPARE(status->property("state").toString(), QStringLiteral("success"));
    QVERIFY(testPb->isEnabled());
}

namespace {
// 找某页签下的通知状态标签（SettingDialog 两个页签的 label objectName 都是 notifyTestStatus）。
QLabel *statusLabelInTab(QTabWidget *tabs, const QString &tabTextPart)
{
    for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->tabText(i).contains(tabTextPart)) {
            return tabs->widget(i)->findChild<QLabel *>(QStringLiteral("notifyTestStatus"));
        }
    }
    return nullptr;
}
} // namespace

void MailRequestTest::settingDialogBuildsAllPagesAndSyncsCategory()
{
    ConfigData config;
    core::ConfigService settings;
    settings.setValue(core::kSettingsDialogTabIndex, 0);
    settings.setValue(core::kSettingsDialogGeometry, QByteArray());
    core::LogBus log;
    app::NotificationService notifications(nullptr, nullptr, &config, &log);

    SettingDialog dialog(&notifications, &config, settings);
    dialog.setUp();

    QTabWidget *tabs = dialog.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
    QListWidget *categories = dialog.findChild<QListWidget *>(QStringLiteral("settingsCategories"));
    QVERIFY(tabs != nullptr);
    QVERIFY(categories != nullptr);
    QCOMPARE(tabs->count(), 9);
    QCOMPARE(categories->count(), tabs->count());

    // 左侧分类列表与页签双向同步。
    categories->setCurrentRow(5);
    QCOMPARE(tabs->currentIndex(), 5);
    tabs->setCurrentIndex(2);
    QCOMPARE(categories->currentRow(), 2);

    // 最小尺寸与默认尺寸钳制在当前屏幕可用工作区内。
    QScreen *screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);
    const QRect avail = screen->availableGeometry();
    QVERIFY(dialog.minimumWidth() <= avail.width());
    QVERIFY(dialog.minimumHeight() <= avail.height());
}

void MailRequestTest::settingDialogWireServiceEventsDeliversServiceSignals()
{
    ConfigData config;
    core::ConfigService settings;
    settings.setValue(core::kSettingsDialogTabIndex, 0);
    settings.setValue(core::kEmailNotifyEmailNotifyEn, true);
    core::LogBus log;
    app::NotificationService notifications(nullptr, nullptr, &config, &log);

    SettingDialog wired(&notifications, &config, settings);
    wired.setUp();
    wired.wireServiceEvents();

    // 反面对照：未调用 wireServiceEvents() 的对话框不应收到页面更新。
    SettingDialog unwired(&notifications, &config, settings);
    unwired.setUp();

    QTabWidget *wiredTabs = wired.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
    QTabWidget *unwiredTabs = unwired.findChild<QTabWidget *>(QStringLiteral("settingsTabs"));
    QVERIFY(wiredTabs != nullptr && unwiredTabs != nullptr);
    QLabel *mailLabel = statusLabelInTab(wiredTabs, QStringLiteral("邮件通知"));
    QLabel *wxLabel = statusLabelInTab(wiredTabs, QStringLiteral("微信通知"));
    QLabel *webhookLabel = statusLabelInTab(wiredTabs, QStringLiteral("Webhook"));
    QLabel *unwiredMail = statusLabelInTab(unwiredTabs, QStringLiteral("邮件通知"));
    QLabel *unwiredWx = statusLabelInTab(unwiredTabs, QStringLiteral("微信通知"));
    QLabel *unwiredWebhook = statusLabelInTab(unwiredTabs, QStringLiteral("Webhook"));
    QVERIFY(mailLabel && wxLabel && webhookLabel && unwiredMail && unwiredWx && unwiredWebhook);
    const QString initialUnwiredMail = unwiredMail->text();
    const QString initialUnwiredWx = unwiredWx->text();
    const QString initialUnwiredWebhook = unwiredWebhook->text();

    // 启用邮件复选框真实存在并勾选（回执到达后测试按钮按启用态恢复可点）。
    QCheckBox *mailEnable = nullptr;
    for (QCheckBox *cb : wired.findChildren<QCheckBox *>()) {
        if (cb->text() == QStringLiteral("启用邮件通知")) {
            mailEnable = cb;
            break;
        }
    }
    QVERIFY(mailEnable != nullptr);
    mailEnable->setChecked(true);

    // 真实 NotificationService 实例发出邮件回执信号（QueuedConnection 投递到控件）。
    emit notifications.mailStatus(QStringLiteral("邮件通知发送成功"));
    emit notifications.mailResult(app::DeliveryState::Success, QStringLiteral("邮件通知发送成功"));
    QTRY_COMPARE_WITH_TIMEOUT(mailLabel->text(), QStringLiteral("邮件通知发送成功"), 3000);
    QCOMPARE(mailLabel->property("state").toString(), QStringLiteral("success"));
    // 未接线的反面对照对话框保持原文案不变，证明变化来自 wireServiceEvents 接线。
    QCOMPARE(unwiredMail->text(), initialUnwiredMail);

    emit notifications.mailStatus(QStringLiteral("邮件通知发送失败，错误详情：认证失败"));
    emit notifications.mailResult(app::DeliveryState::Failure, QStringLiteral("邮件通知发送失败，错误详情：认证失败"));
    QTRY_COMPARE_WITH_TIMEOUT(mailLabel->text(),
                              QStringLiteral("邮件通知发送失败，错误详情：认证失败"), 3000);
    QCOMPARE(mailLabel->property("state").toString(), QStringLiteral("error"));

    // 微信通知回执信号同样到达微信设置页控件。
    emit notifications.wxNotifyStatus(QStringLiteral("微信通知发送成功"));
    QTRY_COMPARE_WITH_TIMEOUT(wxLabel->text(), QStringLiteral("微信通知发送成功"), 3000);
    QCOMPARE(wxLabel->property("state").toString(), QStringLiteral("success"));
    QCOMPARE(unwiredWx->text(), initialUnwiredWx);

    emit notifications.wxNotifyStatus(QStringLiteral("微信通知发送失败"));
    QTRY_COMPARE_WITH_TIMEOUT(wxLabel->text(), QStringLiteral("微信通知发送失败"), 3000);
    QCOMPARE(wxLabel->property("state").toString(), QStringLiteral("error"));

    // Webhook 投递回执按结构化枚举着色，并解除未接线对照页的静态文案。
    emit notifications.webhookResult(app::DeliveryState::Success, QStringLiteral("Webhook 通知发送成功"));
    QTRY_COMPARE_WITH_TIMEOUT(webhookLabel->text(), QStringLiteral("Webhook 通知发送成功"), 3000);
    QCOMPARE(webhookLabel->property("state").toString(), QStringLiteral("success"));
    QCOMPARE(unwiredWebhook->text(), initialUnwiredWebhook);

    emit notifications.webhookResult(app::DeliveryState::Failure,
                                     QStringLiteral("Webhook 通知发送失败：服务器返回 HTTP 500"));
    QTRY_COMPARE_WITH_TIMEOUT(webhookLabel->text(),
                              QStringLiteral("Webhook 通知发送失败：服务器返回 HTTP 500"), 3000);
    QCOMPARE(webhookLabel->property("state").toString(), QStringLiteral("error"));
}

void MailRequestTest::cdnNodeDirtyHighlightAndCloseReminderAreConsistent()
{
    ConfigData config;
    core::ConfigService settings;
    settings.setValue(core::kSettingsDialogTabIndex, 0);
    settings.setValue(core::kSettingsDialogGeometry, QByteArray());
    // 用例依赖「初次配置 CDN」的干净起点：清掉上一轮/前一用例留下的注册表状态，
    // 否则启用开关已勾选、selected_ip 已落盘时会误判 dirty 与信号次数。
    settings.setValue(core::kCdnProxyEnabled, false);
    settings.setValue(core::kCdnProxySelectedIp, QStringLiteral("1.1.1.1"));
    settings.setValue(core::kCdnProxyIpList, QString());
    core::LogBus log;
    app::NotificationService notifications(nullptr, nullptr, &config, &log);
    SettingDialog dialog(&notifications, &config, settings);
    dialog.setUp();
    bool shellHintOk = false;
    for (QLabel *lab : dialog.findChildren<QLabel *>(QStringLiteral("settingsHint"), Qt::FindDirectChildrenOnly)) {
        if (lab->text().contains(QStringLiteral("带“应用”按钮的项需点击后生效"))) {
            shellHintOk = true;
        }
    }
    QVERIFY(shellHintOk);

    QComboBox *cdnCombo = dialog.findChild<QComboBox *>(QStringLiteral("cdnNodeCombo"));
    QPushButton *applyPb = dialog.findChild<QPushButton *>(QStringLiteral("cdnApplyButton"));
    QVERIFY(cdnCombo != nullptr && applyPb != nullptr);
    if (cdnCombo->count() < 2) {
        dialog.appendCdnDnsAddresses(QStringList{QStringLiteral("1.1.1.1"), QStringLiteral("2.2.2.2")});
    }
    QVERIFY(cdnCombo->count() >= 2);
    QVERIFY(!applyPb->property("dirty").toBool());

    QSignalSpy cdnChangedSpy(&dialog, &SettingDialog::cdnConfigChanged);
    const int changedBefore = cdnChangedSpy.count();
    const int otherIndex = (cdnCombo->currentIndex() + 1) % cdnCombo->count();
    cdnCombo->setCurrentIndex(otherIndex);
    // 方案 B：切下拉只写配置并标 dirty，不自动触发代理重启；提示“应用后生效”。
    QCOMPARE(cdnChangedSpy.count(), changedBefore);
    QVERIFY(applyPb->property("dirty").toBool());

    // 点击应用：dirty 清除；CDN 启用时投递一次 cdnConfigChanged。
    for (QCheckBox *cb : dialog.findChildren<QCheckBox *>()) {
        if (cb->text().contains(QStringLiteral("启用 CDN"))) {
            cb->setChecked(true);
        }
    }
    const int beforeApply = cdnChangedSpy.count();
    // 启用 CDN 会发起一次 DNS 解析并临时禁用「应用节点」；本用例不连服务器，
    // 补一个解析终态解除忙态，再点击应用。
    dialog.showRegionDnsResult(QStringLiteral("DNS 解析完成"));
    applyPb->click();
    QCOMPARE(cdnChangedSpy.count(), beforeApply + 1);

    // 未应用时关窗：默认按钮是“返回应用”，点它后窗口保持打开；点“仍要关闭”才关闭。
    const int indexBefore = cdnCombo->currentIndex();
    cdnCombo->setCurrentIndex((indexBefore + 1) % cdnCombo->count());
    QVERIFY(applyPb->property("dirty").toBool());
    dialog.show();

    QTimer::singleShot(0, []() {
        QWidget *modal = QApplication::activeModalWidget();
        if (modal == nullptr) return;
        for (QPushButton *b : modal->findChildren<QPushButton *>()) {
            if (b->text() == QStringLiteral("返回应用")) {
                b->click();
                return;
            }
        }
    });
    QVERIFY(!dialog.close());
    QVERIFY(dialog.isVisible());
    QVERIFY(applyPb->property("dirty").toBool());

    QTimer::singleShot(0, []() {
        QWidget *modal = QApplication::activeModalWidget();
        if (modal == nullptr) return;
        for (QPushButton *b : modal->findChildren<QPushButton *>()) {
            if (b->text() == QStringLiteral("仍要关闭")) {
                b->click();
                return;
            }
        }
    });
    QVERIFY(dialog.close());
    QVERIFY(!dialog.isVisible());
}

int main(int argc, char *argv[])
{
    // 控件用例纳入本套件后固定 offscreen 平台，保证无显示服务器的 CI 可运行。
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    }
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("12306-yunying-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_mailrequest"));
    MailRequestTest testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "tst_mailrequest.moc"
