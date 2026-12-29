#ifndef NET_LOGINCLIENT_H
#define NET_LOGINCLIENT_H

#include <QObject>
#include <QPair>
#include <QString>
#include <QTimer>
#include <cstdint>

#include "core/flow/request_token.h"
#include "core/login/login_fsm.h"
#include "core/protocol/request_params.h"
#include "core/session/loginconf.h"
#include "net/contracts/iloginservice.h"
#include "net/common/protocolclient.h"

class QNetworkReply;
class SessionData;

namespace net { class QueryProtocolState; }

// 登录域：login/conf 探测、本地/UAM/短信/扫码登录、cookie 保活、登录后的
// 个人接口初始化。
//
// 只做协议与状态判断，不碰 UI：所有提示一律通过 ILoginService 的信号发出去，
// 由 app 层决定怎么展示。步骤顺序归 LoginFlow：回包函数只陈述事实并派事件，
// 发请求与决定下一步都写在状态机已有的边上。
class LoginClient : public ILoginService, public net::ProtocolClient
{
    Q_OBJECT
public:
    LoginClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                SessionData &session, net::QueryProtocolState &state);

    void initLoginCookie() override;
    void getLoginConf() override;
    void onLogin() override;
    void onSmsVerificationLogin(const QString &verification_code) override;
    void createQrCode() override;
    void pauseQrPolling() override;
    void resumeQrPolling() override;
    void exitQrPolling() override;
    void sendSmsRequest(const QString &idCardNumTail) override;
    void exitSmsWaiting() override;
    void logout() override;
    void reportSessionLost() override;

    core::loginflow::LoginFlowState loginFlowState() const override;

private:
    // A6：网络线程入口守卫（委托 ProtocolClient 基类）。
    bool requireNetworkThread(const char *entry) const;

    using LoginFlowState = core::loginflow::LoginFlowState;
    using LoginFlowEvent = core::loginflow::LoginFlowEvent;
    using LoginContext = core::loginflow::LoginContext;
    using LoginAction = core::loginflow::LoginFlow::Action;

    void setupFlow();
    void attach(LoginFlowState from, LoginFlowEvent event, LoginFlowState to,
                const LoginAction &action);
    // 轮询节奏归状态机：这两个动作只在扫码态的动作里调用。
    void scheduleQrPoll(LoginContext &context);
    void cancelQrPoll(LoginContext &context);
    // 返回本次事件是否被状态机接受；调用方用它发布"命令已被接受"的事实。
    bool advance(LoginFlowEvent event);
    void fail(core::FailureCategory category, const QString &detail);
    void beginRound(LoginContext &context);
    QPair<QString, QString> credentials() const;

    // 请求只由状态机动作调用，回包函数不得直接发下一步请求。
    void requestLoginConf();
    void requestUamtkStatic();
    void requestPasswordStep();
    void requestUamPassword();
    void requestSmsLogin();
    void requestSmsCode();
    void requestWebLogin();
    void requestUamtk();
    void requestUamAuthClient(const QString &apptk);
    void requestCreateQrCode();
    void requestCheckQrCode(const QString &uuid);
    void requestLogout();
    void initMy12306Api();
    void finishLogin();
    void keepLogin();
    // 登录动作开始前兜底捕获匿名 JSESSIONID（正常启动时 initLoginCookieReply
    // 已捕获；这里覆盖"直接进入登录页而没走初始化"的路径）。
    void captureAnonymousSessionIfNeeded();
    void initLoginCookieReply(QNetworkReply *reply);
    void getLoginConfReply(QNetworkReply *reply);
    void passwordPrecheckReply(QNetworkReply *reply);
    void uamtkStaticReply(QNetworkReply *reply);
    void localLoginReply(QNetworkReply *reply);
    void uamPasswordReply(QNetworkReply *reply);
    void smsLoginReply(QNetworkReply *reply);
    void webLoginReply(QNetworkReply *reply);
    void uamtkReply(QNetworkReply *reply);
    void uamAuthClientReply(QNetworkReply *reply);
    void qrFetchReply(QNetworkReply *reply);
    void qrCheckReply(QNetworkReply *reply);
    void smsSendReply(QNetworkReply *reply);
    void logoutReply(QNetworkReply *reply);
    void initMy12306ApiReply(QNetworkReply *reply);

    SessionData &m_session;
    net::QueryProtocolState &m_state;
    // 保活定时器：登录成功后每 5 分钟探测一次登录态。
    QTimer m_keepLoginTimer;
    // 扫码轮询定时器：随本对象活在协议线程，节奏由状态机的 Schedule/Cancel 动作
    // 决定；主线程卡顿、标签页切换都不再改变探测间隔。
    QTimer m_qrPollTimer;
    // N18/N30：取码退避定时器。原来是未追踪的 QTimer::singleShot，切页/注销/
    // 新一轮登录都无法取消，陈旧回调会把 RetryQr 注入无关状态。改为成员定时器，
    // 在 beginRound/cancelQrPoll/exitQrPolling/logout/终态统一 stop。
    QTimer m_qrRetryTimer;
    // 每次排定取码退避时冻结当前轮次；回调据此丢弃跨轮次的陈旧重试。
    core::flow::RoundToken m_qrRetry;
    void cancelQrRetry();
    // 每次发出 checkqr 递增；暂停/离开扫码态也递增，使在途回包成为迟到回包。
    core::flow::RoundToken m_qrPoll;
    // F02：登录轮次代次。beginRound（新一轮登录）/logout 时递增；每个属于
    // 登录流程的请求在发送时冻结当前代次，回包到达时若代次已变说明已被新轮
    // 抢占，直接丢弃，避免上一轮迟到回包推进新一轮状态机。
    core::flow::RoundToken m_round;
    bool isStaleRound(quint64 serial) const { return m_round.isStale(serial); }
    core::loginflow::LoginFlow m_flow;
    LoginContext m_context;
    // 界面投递的短信码：入口动作会先清轮次上下文，先存在这里再灌进新轮次。
    QString m_pendingSmsCode;
    // login/conf 的登录方式开关：本域独占，不再用进程级单例。
    LoginConf m_loginConf;
};

#endif // NET_LOGINCLIENT_H
