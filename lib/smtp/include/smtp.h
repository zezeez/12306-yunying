#pragma once
#include <string>
#include <vector>
#include <map>

#include <QTcpSocket>
#include <QSslSocket>
#include <functional>
#include <QObject>
#include <QByteArray>
#include <queue>
#include <cstdint>

class SmtpBase : public QObject
{
    Q_OBJECT
protected:
    struct EmailInfo
    {
        std::string smtpServer;      // the SMTP server
        std::string serverPort;      // the SMTP server port
        std::string charset;         // the email character set
        std::string sender;          // the sender's name
        std::string senderEmail;     // the sender's email
        std::string password;        // the password of sender
        std::string recipient;       // the recipient's name
        std::string recipientEmail;  // the recipient's email

        std::vector<std::string> recvList; // 收件人列表<email, name>

        std::string subject;         // the email message's subject  邮件主题
        std::string message;         // the email message body   邮件内容

        std::vector<std::string> ccEmail;         // 抄送列表
        std::vector<std::string> attachment; // 附件
    };
public:
    SmtpBase(QObject *parent = nullptr) : QObject(parent)
    {

    }
    ~SmtpBase() override {}
    /**
     * @brief 简单发送文本邮件
     * @param   from 发送者的帐号
     * @param   passs 发送者密码
     * @param   to 收件人
     * @param   subject 主题
     * @param   strMessage  邮件内容
     */

    virtual int sendEmail(const std::string& from, const std::string& passs, const std::string& to, const std::string& subject, const std::string& strMessage) = 0;
    /**
     * @brief 发送邮件，包括附件以及抄送人和多个收件人
     * @param   from 发送者的帐号
     * @param   passs 发送者密码
     * @param   vecTo 收件人列表
     * @param   subject 主题
     * @param   strMessage  邮件内容
     * @param   attachment  附件列表    附件可以是绝对路径，默认是可执行程序目录下
     * @param   ccList  抄送列表
     */
    virtual int sendEmail(const std::string& from, const std::string& passs, const std::vector<std::string>& vecTo,
        const std::string& subject, const std::string& strMessage, const std::vector<std::string>& attachment,const std::vector<std::string>& ccList) = 0;

protected:
    std::queue<struct EmailInfo> emailQueue;
    int curReceiver;
};

enum SMTPSTATUS : std::int8_t {
    EERROR = -1,
    // EINIT = 0,
    EHELO = 0,
    ETOAUTH,
    EMAILFROM,
    ERCPTO,
    EDATA,
    EMAILBODY,
    EEND,
    ERESET,
    EQUIT,
};

enum MAILSTATE : std::uint8_t {
    EMAILSUCCESS = 0,
    EMAILFAILED
};

typedef std::string (*func)();
class SmtpEmail : public SmtpBase
{
    Q_OBJECT
public:
    SmtpEmail(QObject *parent = nullptr);
    ~SmtpEmail() override;

    int sendEmail(const std::string& from, const std::string& passwd, const std::string& to, const std::string& subject, const std::string& strMessage) override;

    int sendEmail(const std::string& from, const std::string& passwd, const std::vector<std::string>& vecTo,
        const std::string& subject, const std::string& strMessage, const std::vector<std::string>& attachment, const std::vector<std::string>& ccList) override;
    std::pair<enum SMTPSTATUS, std::string> smtpProtocolRun(const std::string &input, std::string &error);

    std::string getEmailBody();
    bool mailSuccess();
    // 诊断回调：宿主（app 层）注入日志出口，库本身不直接写 stderr。
    //
    // 附件读不到、编码异常这类事必须让用户看得见——原先只写 std::cerr，
    // release 下界面日志栏里什么都没有，附件被悄悄丢掉也没人知道。
    // 回调可为空：没有宿主关心诊断时，消息直接丢弃。
    void setDiagnosticSink(std::function<void(const QString &)> sink);
    // 报一条诊断（不改变会话结论）。
    void reportDiagnostic(const QString &message) const;

Q_SIGNALS:
    void mailStateNotify(enum MAILSTATE, QString error, QString errorDetail);

private:

    enum SMTPSTATUS status;
    bool isSuccess;
    std::vector<std::function<std::pair<enum SMTPSTATUS, std::string>()>> nextStatus;
#define EXITCODE "221"
    std::map<std::string, std::string> okCode;
    std::map<std::string, std::string> errCode;
    // 诊断出口：宿主注入的日志回调。
    std::function<void(const QString &)> m_diagnosticSink;
};

class SimpleSmtpEmail : public SmtpEmail
{
    Q_OBJECT
public:
    SimpleSmtpEmail(QObject *parent = nullptr);
    ~SimpleSmtpEmail() override;
    int sendEmail(const std::string& from, const std::string& passwd, const std::string& to, const std::string& subject, const std::string& strMessage) override;

    int sendEmail(const std::string& from, const std::string& passwd, const std::vector<std::string>& vecTo,
                  const std::string& subject, const std::string& strMessage, const std::vector<std::string>& attachment,
                  const std::vector<std::string>& ccList) override;
    void connectToHost();
    void setHost(const QString &host);
    void setPort(qint16 port);
    void setSsl(bool ssl);
    void disconnect();
    void readyRead();
    void socketError();
    void sslError(const QList<QSslError> &errors);
    void socketEncrypted();
    void socketStateChanged(QAbstractSocket::SocketState state);

private:
    QString host;
    qint16 port;
    bool ssl;
    QSslSocket *sslSocket;
    // 会话是否已经有了结论。
    //
    // 一次会话只能有一个结论：成功之后服务器断开、失败之后又来一次 TLS 错误，
    // 都不该再报第二次——否则同一个发送会收到"成功"和"失败"两条互相矛盾的回执。
    bool sessionFinished = false;
    // SMTP 应答按行分帧。TCP 可能把一行拆成多次 readyRead，
    // 也可能一次带来多行（含 250- 续行）。先攒缓冲，凑齐一条完整应答再驱动状态机。
    QByteArray rxBuffer;
    // 从 rxBuffer 取出一条完整应答（含所有续行）；不足则原样保留、返回 false。
    // 取出时从缓冲头部移除已消费字节。
    bool takeCompleteReply(std::string &replyOut);
};

