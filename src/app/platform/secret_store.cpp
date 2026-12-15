#include "app/platform/secret_store.h"

#include "app/platform/secretbackend.h"
#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/log/log_bus.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QFuture>
#include <QFutureWatcher>
#include <QSemaphore>
#include <QThread>
#include <QTimer>
#include <QtConcurrent>

#include <atomic>
#include <functional>

namespace app {

namespace {

// 秘密键的界面用名：日志里写"登录密码"比写"login/passwd"有用。
QString secretDisplayName(const QString &key)
{
    if (key == QLatin1String(core::kLoginPasswd)) {
        return QStringLiteral("登录密码");
    }
    if (key == QLatin1String(core::kEmailNotifyAuthCode)) {
        return QStringLiteral("邮箱授权码");
    }
    return key;
}

core::SecretCodec::Result failure(const QString &error)
{
    core::SecretCodec::Result result;
    result.ok = false;
    result.error = error;
    return result;
}

// 非 Windows 平台的钥匙串后端要 fork 外部命令（security / secret-tool），
// 系统可能弹出授权对话框，最长会卡十几秒。DPAPI 是进程内调用，可以留在
// 调用线程；其它后端把任务交给 QtConcurrent 工作线程，调用线程用局部事件
// 循环等待——界面仍能重绘与响应输入，而不是整窗冻住。
//
// busySemaphore 是重入护栏：嵌套事件循环期间用户可能再次触发保存/读取，
// 第二次调用直接失败而不是并发拉起两个钥匙串进程。
//
// 评审 H2：旧实现在 loop 退出后无条件 unlock()——超时分支意味着 worker 仍在
// 跑（或卡死），守卫却已释放，下一次配置提交会再 fork 一个钥匙串进程，互斥
// 承诺当场失效。
//
// 评审 H1（2026-12-14）：H2 的修法把 unlock 交给 worker 里的 RAII 守卫，但
// 用 QMutex 实现即「GUI 线程加锁、worker 线程解锁」，Qt 明确规定这是未定义
// 行为（Windows 下 SRWLock 可能损坏内部状态）。改为 QSemaphore：tryAcquire()
// 在 GUI 线程取得许可，worker 析构时 release() 归还，两个动作都不绑定线程。
//
// P2-A1：守卫与 QFuture 本身绑定而不依赖事件循环——a.exec() 返回后退出期
// 正在飞的那次 protect() 仍会由 worker 归还许可；waitForPending() 同步 drain
// 在途任务，保证 commitNow() 前没有残留 worker 持有许可。

QSemaphore &secretBusySemaphore()
{
    static QSemaphore semaphore(1);
    return semaphore;
}

// 在途任务计数：GUI 线程在投递前 +1，waitForPending() 据此同步 drain。
// 计数递增必须早于 QtConcurrent::run——否则任务已入队但尚未开始执行时，
// 退出路径会看到 0 而提前返回，与尚未启动的 worker 发生静态对象析构竞争。
std::atomic<int> &inFlightCount()
{
    static std::atomic<int> count{0};
    return count;
}

// worker 结束时的 RAII 守卫：无论正常完成还是异常路径，析构都归还许可并
// 递减在途计数。QSemaphore::release() 允许在任意线程调用，不经事件循环。
class TaskGuard
{
public:
    ~TaskGuard()
    {
        secretBusySemaphore().release(1);
        inFlightCount().fetch_sub(1, std::memory_order_acq_rel);
    }
};

core::SecretCodec::Result runSecretTask(const std::function<core::SecretCodec::Result()> &task,
                                        bool offloadFromGuiThread,
                                        const QString &operation)
{
    if (!offloadFromGuiThread || !AppConfig::isGuiThread()) {
        return task();
    }

    if (!secretBusySemaphore().tryAcquire(1)) {
        return failure(QStringLiteral("凭据服务正忙，请稍后重试（%1）").arg(operation));
    }

    // 计数在 GUI 侧、投递之前递增，封堵「任务已入队但 worker 尚未启动」窗口。
    inFlightCount().fetch_add(1, std::memory_order_acq_rel);

    // 守卫随 future 一起交给 worker：RAII 在 worker 线程末尾归还许可，超时
    // 不会提前放开互斥，a.exec() 退出也不会让许可悬挂。
    QFuture<core::SecretCodec::Result> future;
    try {
        future = QtConcurrent::run([task]() -> core::SecretCodec::Result {
            TaskGuard guard;
            return task();
        });
    } catch (...) {
        // 线程池资源错误：没有 worker 接手，许可与计数必须在此对称归还。
        secretBusySemaphore().release(1);
        inFlightCount().fetch_sub(1, std::memory_order_acq_rel);
        return failure(QStringLiteral("无法启动凭据工作线程（%1）").arg(operation));
    }

    // GUI 线程只做有界的等待：正常完成或超时后退出局部事件循环。超时返回
    // 失败，但 worker 仍持有 TaskGuard，直到它自己结束。
    QFutureWatcher<core::SecretCodec::Result> waitWatcher;
    QEventLoop loop;
    QObject::connect(&waitWatcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    waitWatcher.setFuture(future);
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    deadline.start(20000);
    // 快路径：future 在 setFuture 前已完成时，finished 不会驱动尚未启动的 loop。
    if (!future.isFinished()) {
        loop.exec();
    }

    if (!future.isFinished()) {
        return failure(QStringLiteral("%1超时，请检查系统凭据服务").arg(operation));
    }
    try {
        return future.result();
    } catch (...) {
        return failure(QStringLiteral("%1工作线程异常").arg(operation));
    }
}

} // namespace

void SecretStore::waitForPending(core::LogBus *logBus)
{
    // 退出阶段调用：有界自旋等待在途 worker 结束（它们不依赖 GUI 事件循环
    // 即可归还许可）。上限取后端自身超时（20s）再加 10s 余量，避免后端卡死
    // 时进程退出被无限拖住。DPAPI 同步后端不走 offload，计数恒为 0，立即返回。
    constexpr qint64 kMaxWaitMs = 30000;
    QElapsedTimer elapsed;
    elapsed.start();
    while (inFlightCount().load(std::memory_order_acquire) > 0
           && elapsed.elapsed() < kMaxWaitMs) {
        QThread::msleep(2);
    }
    if (inFlightCount().load(std::memory_order_acquire) > 0 && logBus != nullptr) {
        logBus->post(QStringLiteral("凭据服务退出等待超时，仍有 %1 个在途任务")
                         .arg(inFlightCount().load(std::memory_order_acquire)));
    }
}

bool SecretStore::hasPendingTasks()
{
    return inFlightCount().load(std::memory_order_acquire) > 0;
}

core::SecretCodec::Result SecretStore::protect(const QString &key, const QString &plain)
{
    if (plain.isEmpty()) {
        // 空明文就是"没有凭据"：不产生密文，也不需要后端。
        return core::SecretCodec::Result();
    }
    const SecretBackend *backend = writableSecretBackend();
    if (backend == nullptr) {
        return failure(QStringLiteral("本机没有可用的凭据保管后端（需要系统钥匙串或 DPAPI 支持）"));
    }
    return runSecretTask(
        [backend, key, plain]() -> core::SecretCodec::Result {
            QString stored;
            QString error;
            if (!backend->protect(&stored, key, plain, &error)) {
                return failure(error.isEmpty() ? QStringLiteral("凭据写入失败") : error);
            }
            return core::SecretCodec::Result{stored, true, QString()};
        },
        backend->blocksOnExternalProcess(), QStringLiteral("写入凭据"));
}

core::SecretCodec::Result SecretStore::unprotect(const QString &key, const QString &stored)
{
    if (stored.isEmpty()) {
        return core::SecretCodec::Result();
    }
    const SecretBackend *backend = secretBackendFor(stored);
    if (backend == nullptr) {
        return failure(QStringLiteral("无法识别这条凭据的存储格式"));
    }
    return runSecretTask(
        [backend, key, stored]() -> core::SecretCodec::Result {
            QString plain;
            QString error;
            if (!backend->unprotect(&plain, key, stored, &error)) {
                return failure(error.isEmpty() ? QStringLiteral("凭据解密失败") : error);
            }
            return core::SecretCodec::Result{plain, true, QString()};
        },
        backend->blocksOnExternalProcess(), QStringLiteral("读取凭据"));
}

core::SecretCodec::Result SecretStore::removeSecret(const QString &key)
{
    // R2-L8/F22：删除系统凭据后端里的条目。当前平台的可写后端就是当初写入的
    // 后端（同一进程/平台不会中途换后端），用它删除即可；DPAPI 等自包含后端
    // 的 remove() 是 no-op 成功——它们没有独立条目，删配置文件就够了。
    const SecretBackend *backend = writableSecretBackend();
    if (backend == nullptr) {
        return failure(QStringLiteral("本机没有可用的凭据保管后端，无法删除凭据条目"));
    }
    return runSecretTask(
        [backend, key]() -> core::SecretCodec::Result {
            QString error;
            if (!backend->remove(key, &error)) {
                return failure(error.isEmpty() ? QStringLiteral("删除凭据条目失败") : error);
            }
            return core::SecretCodec::Result();
        },
        backend->blocksOnExternalProcess(), QStringLiteral("删除凭据"));
}

QString SecretStore::backendName()
{
    const SecretBackend *backend = writableSecretBackend();
    return backend == nullptr ? QString() : backend->id();
}

namespace {

// core 只认接口，具体实现（平台后端）留在 app 层，避免 core 反向依赖 app。
class SecretCodecAdapter : public core::SecretCodec
{
public:
    void setLogBus(core::LogBus *bus) { m_logBus = bus; }

    Result protect(const QString &key, const QString &plain) const override
    {
        const Result result = SecretStore::protect(key, plain);
        if (!result.ok && m_logBus) {
            m_logBus->post(QStringLiteral("%1未保存：%2")
                               .arg(secretDisplayName(key), result.error));
        }
        return result;
    }

    Result unprotect(const QString &key, const QString &stored) const override
    {
        const Result result = SecretStore::unprotect(key, stored);
        if (!result.ok && m_logBus) {
            m_logBus->post(QStringLiteral("%1无法解密：%2")
                               .arg(secretDisplayName(key), result.error));
        }
        return result;
    }

    bool remove(const QString &key) const override
    {
        const Result result = SecretStore::removeSecret(key);
        if (!result.ok && m_logBus) {
            m_logBus->post(QStringLiteral("%1凭据条目删除失败：%2")
                               .arg(secretDisplayName(key), result.error));
        }
        return result.ok;
    }

private:
    core::LogBus *m_logBus = nullptr;
};

} // namespace

void SecretStore::install(core::LogBus *logBus)
{
    static SecretCodecAdapter adapter;
    adapter.setLogBus(logBus);
    core::setSecretCodec(&adapter);
}

} // namespace app
