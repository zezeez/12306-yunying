#include "app/services/updaterollback.h"

#include "core/update/update_install.h"

#include <QFile>

namespace app {

UpdateRollback::Outcome UpdateRollback::reconcileOnStartup(const QString &installRoot,
                                                            const QString &currentVersionDir)
{
    Outcome outcome;
    const core::update::PendingUpdate pending = core::update::readPendingUpdate(installRoot);
    if (!pending.isValid()) {
        return outcome;
    }
    outcome.pendingTarget = pending.targetDir;

    // 标记指向的就是当前版本：本次启动正是那次更新本身。
    // 等它走到"确认可用"时再删标记——现在就删等于放弃了观察，
    // 新版本这一路上崩了就再也发现不了。
    if (pending.targetDir == currentVersionDir) {
        outcome.reason = QStringLiteral("pending-update-is-current");
        return outcome;
    }

    // 上一次更新没有走完：新版本起不来，旧版本目录还在（它一直没被删）。
    // 把版本指针退回去——指针指向一个起不来的版本，下一次启动还会再坏一次。
    QString error;
    const bool restored = !pending.previousDir.isEmpty() &&
                          core::update::writeVersionPointer(installRoot, pending.previousDir, &error);
    // 标记必须清掉：留着它，下次启动还会再退一次。
    core::update::clearPendingUpdate(installRoot);

    if (restored) {
        outcome.rolledBack = true;
        outcome.restoredVersion = pending.previousDir;
        outcome.reason = QStringLiteral("rolled-back-to-previous-version");
    } else {
        outcome.reason = error.isEmpty() ? QStringLiteral("pending-update-abandoned")
                                         : QStringLiteral("pending-update-abandoned: ") + error;
    }
    return outcome;
}

bool UpdateRollback::markHealthy(const QString &installRoot, const QString &currentVersionDir)
{
    const core::update::PendingUpdate pending = core::update::readPendingUpdate(installRoot);
    if (!pending.isValid()) {
        // 没有悬着的更新：没什么要清的。
        return false;
    }
    if (pending.targetDir != currentVersionDir) {
        // 标记说的是别的版本：不是我们这次该清的。
        return false;
    }
    return core::update::clearPendingUpdate(installRoot);
}

} // namespace app
