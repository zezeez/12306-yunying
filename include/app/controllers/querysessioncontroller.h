#ifndef APP_CONTROLLERS_QUERYSESSIONCONTROLLER_H
#define APP_CONTROLLERS_QUERYSESSIONCONTROLLER_H

#include "core/flow/request_token.h"

#include <QObject>

#include <cstdint>
#include <functional>

class QTimer;

namespace app {

// 查询轮次的完整生命周期（评审 M3 / 11 / A2）：把「单飞占位、代次推进、看门狗、
// 取消投递」这条协议整体收进本控制器，MainWindow 不再持有协议状态与定时器。
//
// 它不认识任何 QWidget、presenter、状态面板或网络服务：外部只注入两个窄回调
//  —— cancel（投递到网络线程）、genSink（代次登记，presenter 借此丢弃迟到回包）。
// A2：单飞名额由本控制器自己的原子量持有，GUI 不再直调 net 层的
// IQueryService::tryBeginTicketQuery()；net 侧只剩自己的执行期防重入。
// 看门狗是它自己的 QTimer。界面文案与提示通过信号交给窗口，
// 因此协议时序可以脱离 GUI 单测。
class QuerySessionController : public QObject
{
    Q_OBJECT

public:
    // cancel: 把「放弃当前轮」投递到网络线程（IQueryService::cancelTicketQuery）。
    using Cancel = std::function<void()>;
    // genSink: 代次登记（QueryPresenter::setAnalysisGeneration）。
    using GenSink = std::function<void(quint64)>;

    explicit QuerySessionController(QObject *parent = nullptr);
    ~QuerySessionController() override;

    void setCancel(Cancel cancel);
    void setGenSink(GenSink sink);
    // 看门狗超时（毫秒）；默认 15000，测试可缩短。
    void setWatchdogIntervalMs(int ms);

    // 发起一轮：先 claim 同步占位；成功才推进代次、启动看门狗、登记代次，
    // 返回本轮 generation；失败返回 0，调用方不得投递查询。
    // claim 必须先于代次推进，否则被丢弃的请求会把在途结果作废（活锁）。
    quint64 beginRound();
    // 纯逻辑入口（单测用）：直接以 claim 结果推进，不触发注入回调、不启表。
    quint64 beginRound(bool claimSucceeded);

    // 看门狗到期：推进代次使迟到回包失效、投递 cancel，返回新 generation。
    quint64 expireWatchdog();

    // 停止查询轮：推进代次、投递 cancel，返回新 generation。
    // retry 决定界面把查询按钮落到"重试"还是"查询"：
    //   用户主动点"停止查询"传 true（上一轮被自己中断）；
    //   抢票流程终止（下单/候补成功、失败、会话失效等）导致的轮次作废传 false
    //   ——查询本身没失败，不能再让按钮停在"重试"。
    quint64 stopRound(bool retry = true);

    // 回包终态到达（成功/失败）：停看门狗，不推进代次（结果已被 presenter 接受）。
    void settle();
    // F10：带轮次身份的失败终态。只有 generation 与当前活跃轮一致时才收口；
    // 旧轮失败不得停新轮看门狗或清新轮忙态。返回是否受理。
    bool settle(quint64 generation);

    // 终态身份判定：只有当前轮的回包才被接受。
    bool accepts(quint64 generation) const
    {
        return generation != 0 && m_generation.isCurrent(generation);
    }

    quint64 generation() const { return m_generation.value(); }
    bool roundActive() const { return m_roundActive; }
    bool watchdogActive() const;

signals:
    // 看门狗到期：窗口负责解除忙态、落超时提示（协议状态已由本控制器收口）。
    void watchdogTimedOut();
    // 查询轮被停止：窗口负责解除忙态；retry 决定按钮文案与提示落点。
    void roundStopped(bool retry);

private:
    // A2：单飞名额只由 app 侧持有；tryClaim 失败时整轮不得发生。
    bool tryClaim();
    void releaseClaim();
    // 代次推进的唯一出口：递增、置活跃、登记给 genSink。
    quint64 advance();
    // 收尾：归还名额 + 推进代次 + 停表 + 投递 cancel，供 expire/stop 共用。
    quint64 abortRound();

    core::flow::SingleFlight m_flight;
    Cancel m_cancel;
    GenSink m_genSink;
    QTimer *m_watchdog = nullptr;
    core::flow::RoundToken m_generation;
    bool m_roundActive = false;
};

} // namespace app

#endif // APP_CONTROLLERS_QUERYSESSIONCONTROLLER_H
