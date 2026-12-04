#ifndef APP_SERVICES_MAILREQUESTREGISTRY_H
#define APP_SERVICES_MAILREQUESTREGISTRY_H

#include <QHash>
#include <QObject>
#include <QString>

class QTimer;
class SimpleSmtpEmail;

namespace app {

// 一次 SMTP 会话超过这么久还没结束，就当它没成。
constexpr int kMailTimeoutMs = 15 * 1000;

// 邮件发送的会话管理。
//
// 旧实现只有一份 SMTP 会话和一份定时器：第二封邮件撞上第一封还在发的时候，
// 会复用同一个会话——而会话是有状态的协议机，正走在半路上——第二封因此被写坏
// 或者直接丢掉；两封还共用一个定时器，先发那封的定时器会把后发的一起掐掉，
// 而且"完成"与"超时"两套清理各写一遍，谁先到谁说了算。
//
// 这里把一次发送当成一件独立的事：
//   * 每次发送一个自己的会话与自己的定时器；
//   * 用请求号把"完成"和"超时"对到同一次发送上；
//   * 完成与超时共用同一个终止入口，且只生效一次（幂等）——
//     超时之后才到的完成通知会被忽略，反之亦然。
class MailRequestRegistry : public QObject
{
    Q_OBJECT
public:
    explicit MailRequestRegistry(QObject *parent = nullptr);
    ~MailRequestRegistry() override;

    // 开始一次发送：登记请求号，把会话交给本管理器（所有权随之转移）。
    // 返回 0 表示会话不可用，调用方应当放弃这次发送。
    quint64 begin(SimpleSmtpEmail *smtp, int timeoutMs);

    // 结束一次发送：完成与超时共用这一个入口。
    // 返回 false 表示这次发送已经结束过了——第二次到达被忽略（幂等）。
    bool finish(quint64 requestId, bool success, const QString &error,
                const QString &errorDetail);

    // 当前在途的发送数。
    int inFlight() const { return int(m_requests.size()); }

signals:
    // 一次发送结束（每次发送只发一次）。
    void mailFinished(quint64 requestId, bool success, const QString &error,
                      const QString &errorDetail);

private:
    struct Request {
        quint64 id = 0;
        SimpleSmtpEmail *smtp = nullptr;
        QTimer *timer = nullptr;
    };

    quint64 m_nextId = 0;
    QHash<quint64, Request> m_requests;
};

} // namespace app

#endif // APP_SERVICES_MAILREQUESTREGISTRY_H
