#ifndef NET_ILOGINSERVICE_H
#define NET_ILOGINSERVICE_H

#include <QObject>
#include <QString>
#include <QVariantMap>

// 登录域对界面的唯一接口：扫码/短信/UAM 的启动入口，以及登录态与二维码状态的回调。
//
// 信号定义在接口上：界面 connect 时不认识 LoginClient，也就不依赖它的实现细节。
// LoginClient 仍然继承 QObject（经这里的基类），信号由它 emit。
class ILoginService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~ILoginService() override = default;

    virtual void initLoginCookie() = 0;
    virtual void getLoginConf() = 0;
    virtual void onLogin() = 0;
    virtual void onSmsVerificationLogin(const QString &verification_code) = 0;
    virtual void createQrCode() = 0;
    virtual void checkQrCode(const QString &uuid) = 0;
    virtual void sendSmsRequest(const QString &idCardNumTail) = 0;
    virtual void logout() = 0;
    virtual void loginIndex() = 0;
    virtual void passportUamtk() = 0;

signals:
    void loginSucceeded();
    void logoutSucceeded();
    void hideQrCodeTabRequested();
    void showQrCodeTabRequested();
    void showSmsVerificationRequested();
    void hideSmsVerificationRequested();
    void hideUserNamePasswordRequested();
    void showUserNamePasswordRequested();
    void showLoadingQrCodeRequested();
    void loadedQrCodeReceived(const QVariantMap &data);
    void qrCodeStatusChanged(int status);
    void loginReminderChanged(const QString &message);
    void mainWindowShowRequested();
};

#endif // NET_ILOGINSERVICE_H
