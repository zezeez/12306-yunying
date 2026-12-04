#include <QtTest>

#include <QSignalSpy>
#include <QStringList>
#include <QVector>

#include "app/services/mailrequestregistry.h"
#include "app/services/notificationservice.h"
#include "core/config/configdata.h"
#include "core/log/log_bus.h"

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
// 旧实现只有一份 SMTP 会话和一份定时器：第二封撞上第一封还在发的时候，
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

QTEST_MAIN(MailRequestTest)

#include "tst_mailrequest.moc"
