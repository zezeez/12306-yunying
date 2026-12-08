#include "app/controllers/querysessioncontroller.h"

namespace app {

QuerySessionController::QuerySessionController(QObject *parent)
    : QObject(parent)
{
}

quint64 QuerySessionController::beginRound(bool claimSucceeded)
{
    if (!claimSucceeded) {
        return 0;
    }
    ++m_generation;
    m_roundActive = true;
    return m_generation;
}

quint64 QuerySessionController::expireWatchdog()
{
    ++m_generation;
    m_roundActive = false;
    return m_generation;
}

quint64 QuerySessionController::stopRound()
{
    ++m_generation;
    m_roundActive = false;
    return m_generation;
}

} // namespace app
