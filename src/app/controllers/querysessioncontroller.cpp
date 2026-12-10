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

void QuerySessionController::setClaim(Claim claim)
{
    m_claim = std::move(claim);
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
    // claim 必须在推进代次/启动看门狗之前同步完成；失败则整轮不得发生。
    const bool claimed = m_claim ? m_claim() : false;
    if (!claimed) {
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
}

bool QuerySessionController::watchdogActive() const
{
    return m_watchdog != nullptr && m_watchdog->isActive();
}

} // namespace app
