#ifndef CORE_LOGIN_LOGIN_FSM_H
#define CORE_LOGIN_LOGIN_FSM_H

#include <QMetaType>
#include <QString>

#include "core/login/login_flow.h"
#include "core/orderflow/flow_context.h"
#include "core/orderflow/flow_machine.h"

namespace core::loginflow {

// 登录流程的状态。「登录成功」只有 LoginSucceeded 一个落点：本地密码、
// UAM、短信、扫码四条入口共用后半段（建会话 → 取 tk → 授权客户端 → conf），
// 不再由每个回包各自决定下一步调哪个请求。
enum LoginFlowState {
    LoginIdle,
    LoginProbingConf,        // POST /otn/login/conf
    LoginCheckingUam,        // POST /passport/web/auth/uamtk-static
    LoginSubmittingPassword, // 本地登录 / UAM 前置校验（由 context.uam 决定）
    LoginSubmittingUam,      // POST /passport/web/login
    LoginSubmittingSms,      // 短信验证码（UAM 或本地）
    LoginWaitingSms,         // 已告知界面需要短信码，等待输入与发送
    LoginEstablishingSession,// POST /otn/login/userLogin
    LoginFetchingToken,      // POST /passport/web/auth/uamtk
    LoginAuthorizingClient,  // POST /otn/uamauthclient
    LoginFetchingQr,         // POST /passport/web/create-qr64
    LoginPollingQr,          // POST /passport/web/checkqr
    LoginLoggingOut,
    LoginSucceeded,
    LoginFailed,
    LoginCancelled
};

// 状态机只接收「这一步发生了什么」。事件名不携带「下一步去哪」，
// 落点由转移表唯一决定；迟到的回包在旧状态下找不到边，会被拒绝。
enum class LoginFlowEvent {
    None,
    BeginConf,        // 探测登录态（组合根在登录态失效时调用）
    BeginPassword,    // 账号密码登录按钮
    BeginSms,         // 短信码提交
    SmsRequested,     // 界面请求发送短信码
    BeginQr,          // 扫码入口
    RefreshQr,        // 扫码中刷新二维码
    RetryQr,          // 退避时间到，重新取码
    ScheduleQrRetry,  // 取码失败但可重试：安排退避
    // 扫码轮询的节奏是状态机语义，不是界面定时器：
    // ScheduleQrPoll 安排下一次探测，CancelQrPoll 作废在途回包并停表；
    // PollQr 只表示"轮询时刻到，探测一次"，两者都不由视图驱动。
    ScheduleQrPoll,
    CancelQrPoll,
    // P1-5：用户离开扫码页（切到密码/短信页）时显式退出扫码态回 Idle，
    // 使后续 BeginPassword/BeginSms 有边可达；CancelQrPoll 是 self-loop，
    // 只停轮询不改状态，无法承担"切页"语义。
    ExitQr,
    ExitSms,          // 用户从短信验证页返回密码登录/关闭登录框：退出等待短信态
    PollQr,           // 轮询扫码结果
    Succeeded,        // 当前步骤成功
    UamPrechecked,    // 前置校验通过，进入 UAM 密码提交
    NeedUam,          // 本地端点要求切统一认证
    NeedSms,          // 服务端要求短信验证码
    QrConfirmed,      // checkqr 状态 2：手机端已授权
    QrExpired,        // checkqr 状态 3/5：二维码失效或异常
    NoSession,        // conf 明确未登录且未开 UAM
    SessionLost,      // uamtk-static 判定会话已失效
    BeginLogout,
    Failed
};

// 一轮登录里在状态之间流转的数据。不存放明文密码：凭据始终从流程开始时
// 冻结的 ConfigSnapshot 读取，避免把口令复制进另一个长生命周期对象。
class LoginContext : public core::orderflow::FlowContext
{
public:
    bool uam = false;             // 本轮走统一认证还是本地端点
    QString smsCode;              // 用户提交的短信码
    QString smsIdCardTail;        // 发送短信码需要的证件号后四位
    QString qrUuid;               // 当前二维码的轮询标识
    QString apptk;                // uamtk 回包产物，授权客户端时消费
    int qrRetry = 0;              // 取码退避次数
    int qrPollBackoff = 0;        // 连续无变化的轮询次数，决定下一次间隔
    int lastQrStatus = -1;        // 上一次 checkqr 状态；变化时重置退避

    void clear() override
    {
        core::orderflow::FlowContext::clear();
        uam = false;
        smsCode.clear();
        smsIdCardTail.clear();
        qrUuid.clear();
        apptk.clear();
        qrRetry = 0;
        qrPollBackoff = 0;
        lastQrStatus = -1;
    }
};

// 回包判定是纯函数：net 层只把 QNetworkReply 解析成事实，判定结果统一
// 映射成事件。这样「result_code 91 是什么意思」「loginCheck=Y 意味着什么」
// 都能在不联网的单测里钉住，而不是藏在 switch 的分支里。
enum class LoginVerdict {
    Proceed,     // Succeeded
    PollAgain,   // ScheduleQrPoll：扫码仍在等待，按退避安排下一次探测
    NeedUam,
    // checkLoginVerify 前置校验通过（login_check_code==0）：这只是"可以去提交
    // web/login"，不是登录成功。N26 修复前被错当成 Proceed→LoginSucceeded，
    // 密码从未提交就宣布已登录。映射到 LoginFlowEvent::UamPrechecked。
    UamPrechecked,
    NeedSms,
    NoSession,
    SessionLost,
    QrConfirmed,
    QrExpired,
    Retry,       // ScheduleQrRetry
    Ignore,      // 事实已发布，但状态不动（如轮询 0/1、提示类错误码）
    Failed
};

LoginVerdict judgeLocalLoginReply(const LocalLoginReply &reply);
LoginVerdict judgePasswordPrecheckReply(bool replyOk, int resultCode, int loginCheckCode);
LoginVerdict judgeUamPasswordReply(bool replyOk, int resultCode);
LoginVerdict judgeWebLoginReply(bool replyOk);
LoginVerdict judgeUamtkReply(bool replyOk, int resultCode, bool hasApptk);
LoginVerdict judgeClientAuthReply(bool replyOk, int resultCode);
LoginVerdict judgeLoginConfReply(bool replyOk, bool isLogin, bool isUamLogin);
LoginVerdict judgeUamtkStaticReply(bool replyOk, int resultCode);
LoginVerdict judgeQrFetchReply(bool replyOk, int resultCode, bool retriableError,
                               int retry, int maxRetries);
// qrStatus 来自 checkqr 回包的 result_code：0 待扫、1 已扫未确认、2 已确认、3/5 失效。
// 0/1 与瞬时网络错误返回 PollAgain，由状态机安排下一次轮询。
LoginVerdict judgeQrCheckReply(bool replyOk, int qrStatus);
// 轮询间隔：连续无变化时 1s→2s→3s→4s→5s 封顶，状态变化后调用方清零回到 1s。
int qrPollDelayMs(int backoff);
LoginVerdict judgeLogoutReply(bool replyOk);

LoginFlowEvent eventOf(LoginVerdict verdict);

// 诊断用的稳定短名：状态机拒绝事件时要把「哪个事件、处在哪个状态」写进日志，
// 否则 "当前登录状态不接受该步骤" 无法定位。返回字面量，不参与翻译。
const char *loginFlowEventName(LoginFlowEvent event);
const char *loginFlowStateName(LoginFlowState state);

// 登录状态机：转移表在构造期固定，运行期只允许给已有边挂动作。
// 动作只发本步请求（或发布一个流程内事实），下一步去哪由表决定。
class LoginFlow : public core::orderflow::FlowMachine<LoginFlowState, LoginFlowEvent, LoginContext>
{
public:
    LoginFlow();

    bool canBeginConf() const { return hasEdge(state(), LoginFlowEvent::BeginConf); }
    bool canBeginPassword() const { return hasEdge(state(), LoginFlowEvent::BeginPassword); }
    bool canBeginQr() const { return hasEdge(state(), LoginFlowEvent::BeginQr); }
    // B4：只有 WaitingSms 态才接受发送短信码；界面据此在请求被接受后才启动倒计时。
    bool canSendSms() const { return hasEdge(state(), LoginFlowEvent::SmsRequested); }
    // 轮询只在扫码态可排期/取消：视图切换只能投递意图，不能越过状态机改节奏。
    bool canScheduleQrPoll() const { return hasEdge(state(), LoginFlowEvent::ScheduleQrPoll); }
    bool canCancelQrPoll() const { return hasEdge(state(), LoginFlowEvent::CancelQrPoll); }
    // P1-5：离开扫码页后应能进入 Idle，供密码/短信入口抢占。
    bool canExitQr() const { return hasEdge(state(), LoginFlowEvent::ExitQr); }
    // H4：离开短信验证页后应能回到 Idle，供密码/扫码入口抢占。
    bool canExitSms() const { return hasEdge(state(), LoginFlowEvent::ExitSms); }
};

} // namespace core::loginflow

// 状态要跨线程送到界面，排队连接必须先注册。
Q_DECLARE_METATYPE(core::loginflow::LoginFlowState)

#endif // CORE_LOGIN_LOGIN_FSM_H
