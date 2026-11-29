#ifndef NET_LOGINCLIENT_H
#define NET_LOGINCLIENT_H

#include <QObject>
#include <QString>

#include "core/net/request_params.h"

class QNetworkReply;
class NetHelper;

// 登录域：login/conf 探测、UAM 统一认证、扫码登录、短信验证码、cookie 保活、
// 登录后的个人接口初始化。
//
// 只做协议与状态判断，不碰 UI：所有提示一律通过 NetHelper 的信号发出去，
// 由 app 层决定怎么展示。NetHelper 仍保留同名方法作为一行转发，等 UI 调用点
// 迁移完成后再删。
class LoginClient : public QObject
{
    Q_OBJECT
public:
    explicit LoginClient(NetHelper &owner);

    void initLoginCookie();
    void initLoginCookieReply(QNetworkReply *reply);
    void getLoginConf();
    void getLoginConfReply(QNetworkReply *reply);
    void onLogin();
    void onSmsVerificationLogin(const QString &verification_code);
    void onLoginUamReply(QNetworkReply *reply);
    void isUamLogin();
    void isUamLoginReply(QNetworkReply *reply);
    void loginForUam(core::RequestParams &param);
    void loginForUamReply(QNetworkReply *reply);
    void loginForLocationPasscode(core::RequestParams &param);
    void loginForLocation();
    void loginForLocationPasscodeReply(QNetworkReply *reply);
    void loginIndex();
    void keepLogin();
    void loginSuccess();
    void logout();
    void logoutReply(QNetworkReply *reply);
    void createQrCode();
    void createQrCodeReply(QNetworkReply *reply);
    void checkQrCode(const QString &uuid);
    void checkQrCodeReply(QNetworkReply *reply);
    void sendSmsRequest(const QString &idCardNumTail);
    void sendSmsRequestReply(QNetworkReply *reply);
    void passportUamtk();
    void passportUamtkReply(QNetworkReply *reply);
    void passportUamtkClient(const QString &apptk);
    void passportUamtkClientReply(QNetworkReply *reply);
    void initMy12306Api();
    void initMy12306ApiReply(QNetworkReply *reply);

private:
    NetHelper &owner;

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

#endif // NET_LOGINCLIENT_H
