#ifndef NET_LOGINCLIENT_H
#define NET_LOGINCLIENT_H

#include <QObject>
#include <QString>
#include <QTimer>

#include "core/protocol/request_params.h"
#include "net/contracts/iloginservice.h"
#include "net/common/protocolclient.h"

class QNetworkReply;
class SessionData;

namespace net { class QueryProtocolState; }

// 登录域：login/conf 探测、UAM 统一认证、扫码登录、短信验证码、cookie 保活、
// 登录后的个人接口初始化。
//
// 只做协议与状态判断，不碰 UI：所有提示一律通过 ILoginService 的信号发出去，
// 由 app 层决定怎么展示。依赖（传输层、指标、日志、会话、协议状态）在构造时
// 注入，登录域不认识查票、支付、订单流这些兄弟域。
class LoginClient : public ILoginService, public net::ProtocolClient
{
    Q_OBJECT
public:
    LoginClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                SessionData &session, net::QueryProtocolState &state);

    void initLoginCookie() override;
    void initLoginCookieReply(QNetworkReply *reply);
    void getLoginConf() override;
    void getLoginConfReply(QNetworkReply *reply);
    void onLogin() override;
    void onSmsVerificationLogin(const QString &verification_code) override;
    void onLoginUamReply(QNetworkReply *reply);
    void isUamLogin();
    void isUamLoginReply(QNetworkReply *reply);
    void loginForUam(core::RequestParams &param);
    void loginForUamReply(QNetworkReply *reply);
    void loginForLocationPasscode(core::RequestParams &param);
    void loginForLocation();
    void loginForLocationPasscodeReply(QNetworkReply *reply);
    void userLogin() override;
    void userLoginReply(QNetworkReply *reply);
    void keepLogin();
    void loginSuccess();
    void logout() override;
    void logoutReply(QNetworkReply *reply);
    void createQrCode() override;
    void createQrCodeReply(QNetworkReply *reply);
    void checkQrCode(const QString &uuid) override;
    void checkQrCodeReply(QNetworkReply *reply);
    void sendSmsRequest(const QString &idCardNumTail) override;
    void sendSmsRequestReply(QNetworkReply *reply);
    void passportUamtk() override;
    void passportUamtkReply(QNetworkReply *reply);
    void passportUamtkClient(const QString &apptk);
    void passportUamtkClientReply(QNetworkReply *reply);
    void initMy12306Api();
    void initMy12306ApiReply(QNetworkReply *reply);

private:
    SessionData &m_session;
    net::QueryProtocolState &m_state;
    // 保活定时器：登录成功后每 5 分钟探测一次登录态，失效时发 loginStateLost()。
    QTimer m_keepLoginTimer;
    // 扫码取码失败后的退避重试计数：不设上限会在 302/5xx 时形成请求风暴。
    int m_qrCodeRetry = 0;
};

#endif // NET_LOGINCLIENT_H
