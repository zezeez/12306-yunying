#ifndef APP_SHELL_APPRUNTIME_H
#define APP_SHELL_APPRUNTIME_H

class QApplication;

namespace core {
class ConfigService;
class LogBus;
}

namespace app {

// 应用运行时：接管原先塞在 main() 里的启动与停机顺序（网络线程、对象图构造、
// 启动探测、首帧确认、退出顺序、凭据 drain）。main() 只做装配与构造它。
class AppRuntime
{
public:
    AppRuntime(QApplication &app, core::LogBus &logBus, core::ConfigService &configService);
    ~AppRuntime() = default;

    AppRuntime(const AppRuntime &) = delete;
    AppRuntime &operator=(const AppRuntime &) = delete;

    int run();

private:
    QApplication &m_app;
    core::LogBus &m_logBus;
    core::ConfigService &m_configService;
};

} // namespace app

#endif // APP_SHELL_APPRUNTIME_H
