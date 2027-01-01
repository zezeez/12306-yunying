#include "app/platform/secret_store.h"

#include "app/platform/secretbackend.h"
#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/log/log_bus.h"

#include <QAtomicPointer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>

#include <functional>
#include <memory>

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
    if (key == QLatin1String(core::kWebhookNotifyUrl)) {
        return QStringLiteral("Webhook 地址");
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

// 非 Windows 平台的钥匙串后端要 fork 外部命令（security / secret-tool），系统可能弹出
// 授权对话框，最长会卡十几秒。DPAPI 是进程内调用，可以留在调用线程；其它后端把任务交给
// 一条**专用串行工作线程**，调用线程用**条件变量有界等待**结果。
//
// 族A 架构整改（ 第一步）。失效场景：在 GUI 线程把任务 offload 到 QtConcurrent 后，用一个
// 嵌套 QEventLoop 等结果——等待期间会派发事件，用户的重入 setValue 因此能改写活模型，
// 这正是写丢失、嵌套输入覆盖等并发缺陷的源头。去掉嵌套事件循环后：
//   * 等待期间 GUI 不派发任何事件 → 重入无从发生，不再需要 busy 许可 / 跨线程归还守卫；
//   * 所有 offload 凭据任务在这一条 worker 线程上串行执行 → 真正的「单写者」；
//   * 提交/退出只等待队列清空（QWaitCondition 条件变量），契合设计目标。
// 代价：GUI 在外部凭据调用期间会阻塞（上限 kOffloadTimeoutMs），不再重绘——这是用
// 「等待期间的响应性」换「无重入的并发正确性」，与设计取舍一致。
//
// 线程原语一律用 Qt（QThread/QMutex/QWaitCondition），与本仓其余并发代码一致，且不引入
// std::thread 在 MinGW 下对 winpthread 的额外链接依赖。
//
// 一条 job 由调用方与 worker 以 shared_ptr 共同持有：即便调用方超时返回，worker 仍持有该
// job，完成后安全写入并递减在途计数，不会对已析构的栈对象产生悬空引用。
class SecretWorker : public QThread
{
public:
    // 惰性创建。DPAPI 等同步后端不需要 offload，进程全程不创建 worker；
    // 退出时的 waitForPending()/hasPendingTasks() 也不得为了"查询"而把线程拉起来。
    // 只有真正有任务要 offload 时才创建（见 submitOffload）；创建后以堆上泄漏
    // 方式常驻（不在退出时析构 QThread，避免运行中线程被析构的断言/UB）。
    static SecretWorker *existing()
    {
        return s_instance.loadAcquire();
    }

    static SecretWorker &self()
    {
        SecretWorker *worker = s_instance.loadAcquire();
        if (worker == nullptr) {
            worker = new SecretWorker();
            s_instance.storeRelease(worker);
        }
        return *worker;
    }

    // 把 fn 交给 worker 串行执行；调用线程用条件变量有界等待结果。返回 true 表示已完成并
    // 写入 *out。超时返回 false：任务仍在队列里、由 worker 稍后完成（结果丢弃），调用方据此报"超时"。
    // 异步入口：任务完成后把结果排回界面线程回调，调用线程不阻塞。
    void submitAsync(const std::function<core::SecretCodec::Result()> &fn,
                     std::function<void(const core::SecretCodec::Result &)> done)
    {
        auto job = std::make_shared<Job>();
        job->fn = fn;
        job->onDone = std::move(done);
        {
            QMutexLocker locker(&m_mutex);
            if (m_stopping) {
                const core::SecretCodec::Result err = failure(QStringLiteral("凭据工作线程已关停"));
                if (job->onDone) {
                    deliver(std::move(job->onDone), err);
                }
                return;
            }
            m_queue.enqueue(job);
            ++m_pending;
            m_workReady.wakeOne();
        }
    }

    // 把异步结果排回界面线程（无 QCoreApplication 时直接在当前线程回调）。
    static void deliver(std::function<void(const core::SecretCodec::Result &)> onDone,
                        const core::SecretCodec::Result &result)
    {
        if (QCoreApplication::instance() != nullptr) {
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [onDone = std::move(onDone), result]() { onDone(result); },
                Qt::QueuedConnection);
        } else {
            onDone(result);
        }
    }

    // 退出阶段取出唯一实例、停止并 join，随后释放；不留下常驻线程。
    static void shutdownInstance()
    {
        SecretWorker *worker = s_instance.fetchAndStoreRelease(nullptr);
        if (worker != nullptr) {
            {
                QMutexLocker locker(&worker->m_mutex);
                worker->m_stopping = true;
                worker->m_workReady.wakeAll();
            }
            worker->wait();
            delete worker;
        }
    }

    bool submit(const std::function<core::SecretCodec::Result()> &fn,
                core::SecretCodec::Result *out, qint64 timeoutMs)
    {
        auto job = std::make_shared<Job>();
        job->fn = fn;
        {
            QMutexLocker locker(&m_mutex);
            if (m_stopping) {
                return false;
            }
            m_queue.enqueue(job);
            ++m_pending;
            m_workReady.wakeOne();
        }

        QMutexLocker locker(&m_mutex);
        QElapsedTimer waited;
        waited.start();
        while (!job->done) {
            const qint64 remaining = timeoutMs - waited.elapsed();
            if (remaining <= 0) {
                break;
            }
            m_resultReady.wait(&m_mutex, static_cast<unsigned long>(remaining));
        }
        const bool finished = job->done;
        if (finished && out != nullptr) {
            *out = job->result;
        }
        return finished;
    }

    // 是否仍有排队或正在执行的 offload 任务。退出 drain 与  的 hasPendingTasks 用它。
    bool hasPending()
    {
        QMutexLocker locker(&m_mutex);
        return m_pending > 0;
    }

    // 有界等待在途队列清空，供退出 drain 使用。复用 m_resultReady：worker 每完成
    // 一个 job 都会 wakeAll（见 run()），因此不会漏唤醒。与 submit() 的等待一样
    // 在持锁状态下按谓词循环，期间不派发事件——退出阶段本就没有事件循环可依赖。
    bool waitForIdle(qint64 timeoutMs)
    {
        QMutexLocker locker(&m_mutex);
        QElapsedTimer waited;
        waited.start();
        while (m_pending > 0) {
            const qint64 remaining = timeoutMs - waited.elapsed();
            if (remaining <= 0) {
                break;
            }
            m_resultReady.wait(&m_mutex, static_cast<unsigned long>(remaining));
        }
        return m_pending == 0;
    }

protected:
    void run() override
    {
        for (;;) {
            std::shared_ptr<Job> job;
            std::function<void(const core::SecretCodec::Result &)> onDone;
            {
                QMutexLocker locker(&m_mutex);
                while (m_queue.isEmpty() && !m_stopping) {
                    m_workReady.wait(&m_mutex);
                }
                if (m_stopping && m_queue.isEmpty()) {
                    return;
                }
                job = m_queue.dequeue();
                onDone = job->onDone;
            }
            core::SecretCodec::Result result;
            try {
                result = job->fn();
            } catch (...) {
                result = core::SecretCodec::Result{
                    QString(), false, QStringLiteral("凭据工作线程异常")};
            }
            {
                QMutexLocker locker(&m_mutex);
                job->result = result;
                job->done = true;
                --m_pending;
                m_resultReady.wakeAll();
            }
            if (onDone) {
                deliver(std::move(onDone), result);
            }
        }
    }

private:
    struct Job
    {
        std::function<core::SecretCodec::Result()> fn;
        std::function<void(const core::SecretCodec::Result &)> onDone;
        core::SecretCodec::Result result;
        bool done = false;
    };

    // 只有 self() 首次真正需要 offload 时才 new + start；单纯查询不触发。
    SecretWorker() { start(); }

    static QAtomicPointer<SecretWorker> s_instance;

    QMutex m_mutex;
    QWaitCondition m_workReady;   // worker 等待新任务
    QWaitCondition m_resultReady; // 调用方等待结果 / 退出等待队列清空
    QQueue<std::shared_ptr<Job>> m_queue;
    int m_pending = 0;
    bool m_stopping = false;
};

// offload 等待上限：与既有实现的 20s 一致，后端卡死时不让调用线程无限期阻塞。
constexpr qint64 kOffloadTimeoutMs = 20000;

QAtomicPointer<SecretWorker> SecretWorker::s_instance = nullptr;

core::SecretCodec::Result runSecretTask(const std::function<core::SecretCodec::Result()> &task,
                                        bool offloadFromGuiThread,
                                        const QString &operation)
{
    // 同步后端（DPAPI）或非界面线程：直接在调用线程执行，不经过 worker。
    // 非界面线程本就是并发的凭据读取方（见 tst_secret 并发用例），内联执行即可。
    if (!offloadFromGuiThread || !AppConfig::isGuiThread()) {
        return task();
    }
    core::SecretCodec::Result out;
    if (!SecretWorker::self().submit(task, &out, kOffloadTimeoutMs)) {
        return failure(QStringLiteral("%1超时，请检查系统凭据服务").arg(operation));
    }
    return out;
}

} // namespace

void SecretStore::waitForPending(core::LogBus *logBus)
{
    // 退出阶段调用：有界等待在途 worker 任务结束。worker 完成每个 job 都会 wakeAll
    // m_resultReady，改在条件变量上阻塞即可，不再每 2ms 唤醒一次做空轮询。
    // 上限取后端自身超时（20s）再加余量，避免后端卡死时进程退出被无限拖住。
    // DPAPI 同步后端不走 offload，恒无在途任务，立即返回。
    constexpr qint64 kMaxWaitMs = 30000;
    // worker 未创建（同步后端全程没 offload）时无需等待，也不为了"查询"而
    // 把线程拉起来。有界等待与超时日志保持原样。
    SecretWorker *worker = SecretWorker::existing();
    if (worker != nullptr && !worker->waitForIdle(kMaxWaitMs) && logBus != nullptr) {
        logBus->post(QStringLiteral("凭据服务退出等待超时，仍有在途任务未结束"));
    }
}

bool SecretStore::hasPendingTasks()
{
    // 未创建 worker 直接返回 false，不触发惰性创建。
    SecretWorker *worker = SecretWorker::existing();
    return worker != nullptr && worker->hasPending();
}

namespace {

void submitSecretAsync(const std::function<core::SecretCodec::Result()> &task,
                       std::function<void(const core::SecretCodec::Result &)> done)
{
    // 同步后端（DPAPI）直接在调用线程执行即可，无需创建 worker 线程；
    // 结果依旧排回界面线程回调，保证异步 API 的回调线程语义一致。
    if (!done) {
        return;
    }
    const SecretBackend *backend = writableSecretBackend();
    if (backend != nullptr && !backend->blocksOnExternalProcess()) {
        SecretWorker::deliver(std::move(done), task());
        return;
    }
    SecretWorker::self().submitAsync(task, std::move(done));
}

} // namespace

void SecretStore::protectAsync(const QString &key, const QString &plain,
                               std::function<void(const core::SecretCodec::Result &)> done)
{
    if (plain.isEmpty()) {
        SecretWorker::deliver(std::move(done), core::SecretCodec::Result());
        return;
    }
    submitSecretAsync(
        [key, plain]() -> core::SecretCodec::Result {
            const SecretBackend *backend = writableSecretBackend();
            if (backend == nullptr) {
                return failure(QStringLiteral("本机没有可用的凭据保管后端（需要系统钥匙串或 DPAPI 支持）"));
            }
            QString stored;
            QString error;
            if (!backend->protect(&stored, key, plain, &error)) {
                return failure(error.isEmpty() ? QStringLiteral("凭据写入失败") : error);
            }
            return core::SecretCodec::Result{stored, true, QString()};
        },
        std::move(done));
}

void SecretStore::unprotectAsync(const QString &key, const QString &stored,
                                 std::function<void(const core::SecretCodec::Result &)> done)
{
    if (stored.isEmpty()) {
        SecretWorker::deliver(std::move(done), core::SecretCodec::Result());
        return;
    }
    submitSecretAsync(
        [key, stored]() -> core::SecretCodec::Result {
            const SecretBackend *backend = secretBackendFor(stored);
            if (backend == nullptr) {
                return failure(QStringLiteral("无法识别这条凭据的存储格式"));
            }
            QString plain;
            QString error;
            if (!backend->unprotect(&plain, key, stored, &error)) {
                return failure(error.isEmpty() ? QStringLiteral("凭据解密失败") : error);
            }
            return core::SecretCodec::Result{plain, true, QString()};
        },
        std::move(done));
}

void SecretStore::removeAsync(const QString &key,
                              std::function<void(const core::SecretCodec::Result &)> done)
{
    submitSecretAsync(
        [key]() -> core::SecretCodec::Result {
            const SecretBackend *backend = writableSecretBackend();
            if (backend == nullptr) {
                return failure(QStringLiteral("本机没有可用的凭据保管后端，无法删除凭据条目"));
            }
            QString error;
            if (!backend->remove(key, &error)) {
                return failure(error.isEmpty() ? QStringLiteral("删除凭据条目失败") : error);
            }
            return core::SecretCodec::Result();
        },
        std::move(done));
}

void SecretStore::shutdown()
{
    SecretWorker::shutdownInstance();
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
    // 删除系统凭据后端里的条目。当前平台的可写后端就是当初写入的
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
