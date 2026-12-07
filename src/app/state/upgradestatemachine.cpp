#include "app/state/upgradestatemachine.h"

namespace app {

bool UpgradeStateMachine::canBeginDownload() const
{
    // Cancelled / Failed 是上一轮的终点，不是永久锁：用户重新确认更新时
    // 必须能直接从这里再起一轮，不需要重启进程。
    return m_state == UpgradeState::Idle || m_state == UpgradeState::Cancelled
        || m_state == UpgradeState::Failed;
}

bool UpgradeStateMachine::beginDownload()
{
    if (!canBeginDownload()) {
        return false;
    }
    m_state = UpgradeState::Downloading;
    return true;
}

bool UpgradeStateMachine::beginVerifying()
{
    if (m_state != UpgradeState::Downloading) {
        return false;
    }
    m_state = UpgradeState::Verifying;
    return true;
}

bool UpgradeStateMachine::beginInstalling()
{
    if (m_state != UpgradeState::Verifying) {
        return false;
    }
    m_state = UpgradeState::Installing;
    return true;
}

bool UpgradeStateMachine::cancel()
{
    if (!isBusy()) {
        return false;
    }
    m_state = UpgradeState::Cancelled;
    return true;
}

bool UpgradeStateMachine::fail()
{
    if (!isBusy()) {
        return false;
    }
    m_state = UpgradeState::Failed;
    return true;
}

bool UpgradeStateMachine::finish()
{
    if (!isBusy()) {
        return false;
    }
    m_state = UpgradeState::Idle;
    return true;
}

bool UpgradeStateMachine::isBusy() const
{
    return m_state == UpgradeState::Downloading || m_state == UpgradeState::Verifying
        || m_state == UpgradeState::Installing;
}

bool UpgradeStateMachine::isTerminal() const
{
    return m_state == UpgradeState::Cancelled || m_state == UpgradeState::Failed;
}

} // namespace app
