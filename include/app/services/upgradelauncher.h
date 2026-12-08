#ifndef APP_SERVICES_UPGRADELAUNCHER_H
#define APP_SERVICES_UPGRADELAUNCHER_H

#include <QString>

#include <functional>

namespace app {

// 升级完成后的启动策略（评审 M9：从 UpgradeManager 拆出，可独立测试）。
//
// 契约：新版本必须与宿主彻底解耦——宿主随后会 QCoreApplication::exit(0)，
// 若用 QProcess(this) 启动，宿主退出时 QProcess 析构会 kill 掉刚启动的新版本。
// 因此这里只走 detached 启动，并且不保留任何进程对象实例。
//
// 启动函数可注入：生产走 QProcess::startDetached，测试注入假实现验证
// "失败返回 0 / 成功返回 pid" 的语义，不需要真的拉起进程。
class UpgradeLauncher
{
public:
    using StartFn = std::function<bool(const QString &program, qint64 *pid)>;

    explicit UpgradeLauncher(StartFn startFn = {});

    // 成功返回新进程 pid（>0），失败返回 0。不做任何 UI 副作用，
    // 也不负责退出宿主——那是 UpgradeManager 的职责。
    qint64 startDetached(const QString &program) const;

private:
    StartFn m_startFn;
};

} // namespace app

#endif // APP_SERVICES_UPGRADELAUNCHER_H
