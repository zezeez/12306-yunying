#include "app/platform/secret_store.h"

#include "app/platform/secretbackend.h"
#include "core/config/appconfig.h"
#include "core/config/config_keys.h"
#include "core/log/log_bus.h"

#include <QEventLoop>
#include <QFuture>
#include <QFutureWatcher>
#include <QMutex>
#include <QTimer>
#include <QtConcurrent>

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
// busyMutex 是重入护栏：嵌套事件循环期间用户可能再次触发保存/读取，
// 第二次调用直接失败而不是并发拉起两个钥匙串进程。
//
// 评审 H2：旧实现在 loop 退出后无条件 unlock()——超时分支意味着 worker 仍在
// 跑（或卡死），守卫却已释放，下一次配置提交会再 fork 一个钥匙串进程，互斥
// 承诺当场失效。现在把 unlock 绑定到 worker 真正结束的 finished 信号上：
// 守卫随任务存活，超时只让等待方拿到失败，绝不提前放开互斥。
core::SecretCodec::Result runSecretTask(const std::function<core::SecretCodec::Result()> &task,
                                        bool offloadFromGuiThread,
                                        const QString &operation)
{
    if (!offloadFromGuiThread || !AppConfig::isGuiThread()) {
        return task();
    }

    static QMutex busyMutex;
    if (!busyMutex.tryLock()) {
        return failure(QStringLiteral("凭据服务正忙，请稍后重试（%1）").arg(operation));
    }

    QFuture<core::SecretCodec::Result> future = QtConcurrent::run(task);

    // 守卫的释放者：worker 真正结束时才 unlock，然后自毁。堆分配是因为超时
    // 等待结束后本函数就返回了，而 worker 可能还要跑很久才 finished。
    auto *guardWatcher = new QFutureWatcher<core::SecretCodec::Result>();
    QObject::connect(guardWatcher, &QFutureWatcherBase::finished, guardWatcher, [guardWatcher]() {
        busyMutex.unlock();
        guardWatcher->deleteLater();
    });
    guardWatcher->setFuture(future);

    // GUI 线程只做有界的等待：正常完成或超时后退出局部事件循环。超时返回
    // 失败，但上面的 guardWatcher 仍持有着守卫，直到 worker 自己结束。
    QFutureWatcher<core::SecretCodec::Result> waitWatcher;
    QEventLoop loop;
    QObject::connect(&waitWatcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    waitWatcher.setFuture(future);
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    deadline.start(20000);
    loop.exec();

    if (!future.isFinished()) {
        return failure(QStringLiteral("%1超时，请检查系统凭据服务").arg(operation));
    }
    return future.result();
}

} // namespace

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
