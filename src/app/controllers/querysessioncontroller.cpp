#include "app/controllers/querysessioncontroller.h"

#include <QTimer>

namespace app {

QuerySessionController::QuerySessionController(QObject *parent)
    : QObject(parent)
{
    m_watchdog = new QTimer(this);
    m_watchdog->setSingleShot(true);
    m_watchdog->setInterval(15000);
    connect(m_watchdog, &QTimer::timeout, this, [this]() {
        // 看门狗到期是协议事实：推进代次、投递 cancel，再让窗口落 UI 提示。
        expireWatchdog();
        emit watchdogTimedOut();
    });
}

QuerySessionController::~QuerySessionController()
{
    // 析构时停表：避免窗口已删、控制器仍在的结构里出现孤立超时。
    if (m_watchdog != nullptr) {
        m_watchdog->stop();
    }
}

bool QuerySessionController::tryClaim()
{
    // A2：单飞名额从 net 上移到 app。exchange 返回旧值，false 才说明抢到；
    // 与 net 侧原子量脱钩后，GUI 不再有任何跨线程直调网络对象的入口。
    return !m_claimHeld.exchange(true, std::memory_order_acq_rel);
}

void QuerySessionController::releaseClaim()
{
    m_claimHeld.store(false, std::memory_order_release);
}

void QuerySessionController::setCancel(Cancel cancel)
{
    m_cancel = std::move(cancel);
}

void QuerySessionController::setGenSink(GenSink sink)
{
    m_genSink = std::move(sink);
}

void QuerySessionController::setWatchdogIntervalMs(int ms)
{
    if (m_watchdog != nullptr) {
        m_watchdog->setInterval(ms);
    }
}

quint64 QuerySessionController::advance()
{
    ++m_generation;
    m_roundActive = true;
    if (m_genSink) {
        m_genSink(m_generation);
    }
    return m_generation;
}

quint64 QuerySessionController::beginRound()
{
    // 占位必须在推进代次/启动看门狗之前完成；失败则整轮不得发生。
    if (!tryClaim()) {
        return 0;
    }
    const quint64 generation = advance();
    if (m_watchdog != nullptr) {
        m_watchdog->start();
    }
    return generation;
}

quint64 QuerySessionController::beginRound(bool claimSucceeded)
{
    if (!claimSucceeded) {
        return 0;
    }
    return advance();
}

quint64 QuerySessionController::abortRound()
{
    if (m_watchdog != nullptr) {
        m_watchdog->stop();
    }
    // advance 会置 roundActive=true，收尾要立即翻回 false：轮次已被终止。
    const quint64 generation = advance();
    m_roundActive = false;
    if (m_cancel) {
        m_cancel();
    }
    // cancel 已投递后才归还名额：同一 GUI 线程上的下一轮一定排在本轮 cancel 之后。
    releaseClaim();
    return generation;
}

quint64 QuerySessionController::expireWatchdog()
{
    return abortRound();
}

quint64 QuerySessionController::stopRound()
{
    const quint64 generation = abortRound();
    emit roundStopped();
    return generation;
}

void QuerySessionController::settle()
{
    // 正常终态：停表、轮次收敛，不推进代次——这一代的回包已被 presenter 接受。
    if (m_watchdog != nullptr) {
        m_watchdog->stop();
    }
    m_roundActive = false;
    releaseClaim();
}

bool QuerySessionController::settle(quint64 generation)
{
    // F10：失败回包也带轮次身份。必须同时满足「轮仍活跃」与「代次一致」，
    // 否则既可能是旧轮迟到事实，也可能是同一轮重复的 queryFailed。
    if (!m_roundActive || !accepts(generation)) {
        return false;
    }
    settle();
    return true;
}

bool QuerySessionController::watchdogActive() const
{
    return m_watchdog != nullptr && m_watchdog->isActive();
}

} // namespace app
