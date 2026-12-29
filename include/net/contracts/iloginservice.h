#ifndef NET_ILOGINSERVICE_H
#define NET_ILOGINSERVICE_H

#include <QObject>
#include <QString>

#include "core/domain/login_stage.h"
#include "core/login/login_fsm.h"
#include "core/protocol/feedback.h"
#include "core/protocol/http_reply.h"
#include "core/protocol/qrcode.h"

// 登录域对界面的唯一接口：扫码/短信/UAM 的启动入口，以及登录态与二维码状态的回调。
//
// 信号定义在接口上：界面 connect 时不认识 LoginClient，也就不依赖它的实现细节。
// LoginClient 仍然继承 QObject（经这里的基类），信号由它 emit。
//
// 这里只有**事实**：登录成功、登录态失效、当前处于哪种凭据阶段、服务端是否
// 支持扫码登录、二维码是否就绪。界面自己决定这些事实要呈现成什么样子
// （弹窗还是切页签、二维码区要不要露出来）——见 ARCHITECTURE.md 的
// 「网络不发 UI 命令」规则。
//
// 线程契约（R2-P2-01，调用点不再靠猜）：
//   * 网络线程：所有命令入口（initLoginCookie/getLoginConf/onLogin/
//     onSmsVerificationLogin/createQrCode/pauseQrPolling/resumeQrPolling/
//     exitQrPolling/logout 等）。界面必须经 NetworkExecutor::post() 投递；
//     实现内每个入口都有 requireNetworkThread 守卫，release 下也不会静默
//     跨线程执行（仅留诊断日志），调用方无从感知时以拒绝为准。
//   * 状态查询（currentStage 等只读原子/枚举）可从界面线程读取，但不得
//     据此做并发判断——最终裁决在网络线程状态机内完成。
//   * 所有信号以 QueuedConnection 语义跨到界面线程（载荷是 core 值类型）。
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
    // 扫码页可见性：界面只陈述"用户进了/离开扫码页"，何时探测、间隔多少、
    // 何时停表全部由 LoginClient + 登录状态机决定。视图不持有定时器、
    // 也不再投递单步 checkQrCode——主线程卡顿不会改变协议节奏。
    virtual void pauseQrPolling() = 0;
    virtual void resumeQrPolling() = 0;
    // P1-5：用户明确切到密码/短信登录时退出扫码态（PollingQr → Idle），
    // 使 BeginPassword/BeginSms 入口可达。pauseQrPolling 只是暂停（self-loop）。
    virtual void exitQrPolling() = 0;
    virtual void sendSmsRequest(const QString &idCardNumTail) = 0;
    // H4：用户离开短信验证页（返回密码登录/关闭登录框/重开登录框）时退出 WaitingSms，
    // 默认空实现兼容测试替身；LoginClient 在协议线程投递 ExitSms 回 Idle。
    virtual void exitSmsWaiting() {}
    virtual void logout() = 0;
    // 报告登录态失效：仅两类真实源可以调用——保活定时器、下单/候补的失效回包。
    // 自检未登录是稳定状态，不属失效，不得借这个入口通知。
    virtual void reportSessionLost() = 0;
    // 当前登录状态机所处阶段；界面可以观察但不允许驱动单步请求。
    virtual core::loginflow::LoginFlowState loginFlowState() const = 0;

signals:
    // 登录成功（本地登录与统一认证登录说的是同一件事，只有这一个事实）。
    void loginSucceeded();
    void logoutSucceeded();
    // 启动/重探的 getLoginConf 已回包：isLogin=true 表示当前已登录，
    // false 表示未登录。只发布探测结果，不代表登录态"失效"（那是 loginStateLost）。
    void loginConfProbed(bool isLogin);
    // F29：探测本身失败（HTTP 错误 / data 为空）与"服务端明确未登录"是两种事实。
    // 失败不发布 loginConfProbed(false)，避免界面误判为未登录；等待方据此脱离等待。
    void loginProbeFailed(const core::FeedbackMessage &message);
    // A3：getLoginConf 被登录状态机拒绝（例如正处于扫码轮询等在途态）时发布，
    // 让发起方（抢票前置探测）能立即脱离等待，而不是永远等一个不会到达的回包。
    void loginProbeRejected();
    // 服务端是否支持扫码登录。界面据此决定要不要给出扫码入口。
    void qrCodeLoginAvailable(bool available);
    // 二维码正在获取中（还没有拿到图）。
    void qrCodeLoadingChanged(bool loading);
    // 二维码已就绪：一张图片 + 一个轮询标识。
    void qrCodeReceived(const core::QrCodePayload &payload);
    // 扫码状态码（0 未识别 / 1 已识别未授权 / 2 成功 / 3 失效 / 5 系统异常）。
    void qrCodeStatusChanged(int status);
    // 当前登录流程需要哪种凭据。界面自己决定怎么呈现这一阶段。
    void loginStageChanged(core::LoginStage stage);
    // 登录状态机推进一次就发一次；供界面与诊断查看，不用于驱动步骤。
    void loginFlowStateChanged(core::loginflow::LoginFlowState state);
    // P1-5：入口事件被状态机拒绝时发布事实（event 是被拒事件名）。
    // 以前只写 LogBus、不发信号，界面按钮会永久停在"登录中…"。
    void loginFlowRejected(const QString &event);
    // B4：短信请求被状态机接受后才发这条事实；界面收到它才启动 60s 倒计时，
    // 非法状态点击不会"看起来已发送"却永远收不到短信。
    void smsRequestAccepted();
    // M24：服务端确认短信发送成功/失败后才发布，界面据此启动 60s 倒计时或复位并报错。
    void smsSendFinished(bool success, const QString &message);
    // M33：仅在明确的账号/密码被拒时发布，界面据此清掉已存密码与勾选状态。
    void loginCredentialsRejected();
    void loginReminderChanged(const QString &message);
    // 登录态失效（initMy12306Api 返回 /otn/login/init）：只是事实，要不要中止
    // 正在跑的订单流、要不要停抓票，由 app 层统一决定。
    void loginStateLost();
    // 服务端返回的登录提示：只带文本，弹窗样式与标题由界面决定。
    void loginMessage(const QString &message);
};

#endif // NET_ILOGINSERVICE_H
