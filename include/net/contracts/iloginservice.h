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
    // 登录态失效（initMy12306Api 返回 /otn/login/init）：只是事实，要不要中止
    // 正在跑的订单流、要不要停抓票，由 app 层统一决定。
    void loginStateLost();
    // 服务端返回的登录提示：只带文本，弹窗样式与标题由界面决定。
    void loginMessage(const QString &message);
};

#endif // NET_ILOGINSERVICE_H
