#include "app/services/upgradelauncher.h"

#include <QProcess>

namespace app {

UpgradeLauncher::UpgradeLauncher(StartFn startFn)
    : m_startFn(std::move(startFn))
{
}

qint64 UpgradeLauncher::startDetached(const QString &program) const
{
    qint64 pid = 0;
    const bool ok = m_startFn
                        ? m_startFn(program, &pid)
                        : QProcess::startDetached(program, QStringList(), QString(), &pid);
    return (ok && pid > 0) ? pid : 0;
}

} // namespace app
