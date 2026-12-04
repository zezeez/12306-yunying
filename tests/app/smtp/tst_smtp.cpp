#include <QtTest/QtTest>

#include <string>
#include <vector>

#include "lib/smtp/include/smtp.h"

// 地址来自本地配置，CR/LF 混进去就能在 MAIL FROM / RCPT TO 与头字段里追加命令。
// 这道防护属于库契约：调用方可能不止一个，不能靠每个调用点各自记得过滤。
class SmtpTest : public QObject
{
    Q_OBJECT

private slots:
    void rejectsLineBreakInSender();
    void rejectsLineBreakInRecipient();
    void rejectsLineBreakInCc();
    void acceptsPlainAddresses();
};

void SmtpTest::rejectsLineBreakInSender()
{
    SmtpEmail smtp;
    int diagnostics = 0;
    smtp.setDiagnosticSink([&diagnostics](const QString &) { ++diagnostics; });

    const int result = smtp.sendEmail("me@example.com\r\nBCC: evil@example.com", "pwd",
                                      "you@example.com", "subject", "body");
    QCOMPARE(result, EMAILFAILED);
    QCOMPARE(diagnostics, 1);
    QVERIFY(smtp.getEmailBody().empty());
}

void SmtpTest::rejectsLineBreakInRecipient()
{
    SmtpEmail smtp;
    const int result = smtp.sendEmail("me@example.com", "pwd",
                                      "you@example.com\nRCPT TO:<evil@example.com>",
                                      "subject", "body");
    QCOMPARE(result, EMAILFAILED);
    QVERIFY(smtp.getEmailBody().empty());
}

void SmtpTest::rejectsLineBreakInCc()
{
    SmtpEmail smtp;
    const std::vector<std::string> to{"you@example.com"};
    const std::vector<std::string> cc{"cc@example.com\r\nBCC: evil@example.com"};
    const int result = smtp.sendEmail("me@example.com", "pwd", to, "subject", "body",
                                      std::vector<std::string>(), cc);
    QCOMPARE(result, EMAILFAILED);
    QVERIFY(smtp.getEmailBody().empty());
}

void SmtpTest::acceptsPlainAddresses()
{
    SmtpEmail smtp;
    const int result = smtp.sendEmail("me@example.com", "pwd", "you@example.com",
                                      "subject", "body");
    QCOMPARE(result, EMAILSUCCESS);
    const std::string body = smtp.getEmailBody();
    QVERIFY(body.find("From: ") != std::string::npos);
    QVERIFY(body.find("To: ") != std::string::npos);
    QVERIFY(body.find("me@example.com") != std::string::npos);
    QVERIFY(body.find("you@example.com") != std::string::npos);
}

QTEST_GUILESS_MAIN(SmtpTest)

#include "tst_smtp.moc"
