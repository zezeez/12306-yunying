#include <QtTest>

#include <QFuture>
#include <QThread>
#include <QVector>
#include <QtConcurrent>

#include <atomic>

#include "app/platform/secret_store.h"
#include "app/platform/secretbackend.h"
#include "core/protocol/sm4key.h"
#include "lib/sm4/include/sm4.h"

// 无系统钥匙串的 headless CI 上用的内存假后端。只在本机协商不出可写后端时
// 由 initTestCase 装进去，用来验证落盘格式/往返/并发等编排逻辑——这些逻辑
// 与"明文交给谁保管"无关。落盘串用 base64 编码，保证不含明文、往返可逆、
// 坏串可识别。生产代码路径不受影响（override 默认为空）。
class MemoryTestBackend : public app::SecretBackend
{
public:
    QString id() const override { return QStringLiteral("memory-test"); }
    QString prefix() const override { return QStringLiteral("memory-test:v1:"); }

    bool isAvailable(QString *reason = nullptr) const override
    {
        Q_UNUSED(reason)
        return true;
    }

    bool protect(QString *out, const QString &key, const QString &plain, QString *error) const override
    {
        Q_UNUSED(key)
        Q_UNUSED(error)
        const QByteArray payload = (QStringLiteral("v1:") + plain).toUtf8();
        *out = prefix() + QString::fromLatin1(payload.toBase64());
        return true;
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored, QString *error) const override
    {
        Q_UNUSED(key)
        if (!stored.startsWith(prefix())) {
            if (error) {
                *error = QStringLiteral("凭据记录格式不正确");
            }
            return false;
        }
        const QByteArray payload = QByteArray::fromBase64(stored.mid(prefix().size()).toLatin1());
        if (!payload.startsWith("v1:")) {
            if (error) {
                *error = QStringLiteral("凭据记录已损坏");
            }
            return false;
        }
        *plain = QString::fromUtf8(payload.mid(3));
        return true;
    }
};

// 模拟需要外部命令的钥匙串后端：强制 SecretStore 走 QtConcurrent offload
// 路径，用来验证许可由 worker 线程归还（H1），而不是只在同步 DPAPI 路径上测。
class BlockingTestBackend : public MemoryTestBackend
{
public:
    bool blocksOnExternalProcess() const override { return true; }

    bool protect(QString *out, const QString &key, const QString &plain,
                 QString *error) const override
    {
        QThread::msleep(30);
        return MemoryTestBackend::protect(out, key, plain, error);
    }

    bool unprotect(QString *plain, const QString &key, const QString &stored,
                   QString *error) const override
    {
        QThread::msleep(30);
        return MemoryTestBackend::unprotect(plain, key, stored, error);
    }
};

// 凭据保管的落盘格式与后端协商。
//
// 背景（审查报告 Medium 第 8 条）：秘密原来用一把写死在二进制里的密钥
// （SM4_KEY_SECRET）"加密"后写进配置文件——密钥随安装包分发给所有用户，
// 拿到配置文件的任何进程/备份都能解出密码。那不是加密，是编码。
//
// 现在秘密交给操作系统保管（Windows DPAPI / macOS Keychain / Linux libsecret）：
//   * 找不到任何可用后端时宁可不落盘，也不再退回内置密钥；
//   * 落盘串带前缀，读的时候按前缀分派到对应后端；
//   * 旧格式（纯 SM4、DPAPI+SM4）仍然读得出来，下次保存自动升级。
class SecretBackendTest : public QObject
{
    Q_OBJECT

private:
    const app::SecretBackend *m_memoryBackend = nullptr;

private slots:
    void initTestCase();
    void writableBackendIsNegotiated();
    void legacyFormatIsNeverUsedForWriting();
    void protectedValueNeverContainsPlaintext();
    void protectedValueRoundTrips();
    void legacySm4CiphertextIsStillReadable();
    void foreignPlatformFormatIsRejectedWithReason();
    void brokenCiphertextIsRejectedWithReason();
    void emptyPlaintextNeedsNoBackend();
    // A1：反复 protect/unprotect 不泄漏 busy 守卫；退出期 drain 不卡死。
    void repeatedProtectNeverLeavesGuardLocked();
    // H1：offload 路径的许可必须由 worker 归还，连续调用不得永久“正忙”。
    void offloadedProtectReleasesGuardFromWorker();
    // P3-10：并发往返与 drain 后的再次写入；超时路径由门禁静态锁定。
    void concurrentProtectRoundTrips();
    void protectWorksAfterExitDrain();
};

// 本套件验证的是 SecretStore 的编排逻辑（落盘格式/往返/坏串拒绝/并发/退出
// drain），与"明文交给谁保管"无关，必须隔离各平台真实钥匙串——否则：
//   * Linux headless 无 secret-tool，协商不出后端；
//   * macOS headless 有 security 命令但钥匙串未解锁，且后端走异步事件循环，
//     在 APPLESS 测试里卡死。
// 统一装同步内存假后端，让三个平台跑同一条确定路径。
void SecretBackendTest::initTestCase()
{
    static MemoryTestBackend memoryBackend;
    m_memoryBackend = &memoryBackend;
    app::setWritableBackendOverrideForTesting(m_memoryBackend);
}

// 本机必须协商出一个可写后端；写入格式必须带前缀（否则读的时候无从分派）。
void SecretBackendTest::writableBackendIsNegotiated()
{
    const app::SecretBackend *backend = app::writableSecretBackend();
    QVERIFY(backend != nullptr);
    if (!backend) {
        return;
    }
    QVERIFY(backend->writable());
    QVERIFY(!backend->prefix().isEmpty());
    QVERIFY(!app::SecretStore::backendName().isEmpty());
}

// 历史格式（内置密钥）只能读，不能写——否则又退回"密钥在二进制里"的老路。
void SecretBackendTest::legacyFormatIsNeverUsedForWriting()
{
    bool sawLegacy = false;
    for (const app::SecretBackend *backend : app::knownSecretBackends()) {
        if (backend->id() != QLatin1String("sm4-legacy")) {
            continue;
        }
        sawLegacy = true;
        QVERIFY(!backend->writable());
    }
    QVERIFY(sawLegacy);
}

// 落盘串里绝不能出现明文。
void SecretBackendTest::protectedValueNeverContainsPlaintext()
{
    const QString plain = QStringLiteral("hunter2-明文口令");
    const auto stored = app::SecretStore::protect(QStringLiteral("login/passwd"), plain);
    QVERIFY(stored.ok);
    QVERIFY(!stored.value.isEmpty());
    QVERIFY(!stored.value.contains(plain));
}

// 保护 → 解开，往返必须拿回同一份明文。
void SecretBackendTest::protectedValueRoundTrips()
{
    const QString key = QStringLiteral("login/passwd");
    const QString plain = QStringLiteral("s3cret-口令-123");
    const auto stored = app::SecretStore::protect(key, plain);
    QVERIFY(stored.ok);

    const auto back = app::SecretStore::unprotect(key, stored.value);
    QVERIFY(back.ok);
    QCOMPARE(back.value, plain);
}

// 旧格式（纯 SM4）仍然读得出来：用户升级后不必重新输入密码。
// 但它不会再被写出去——下次保存自动升级到平台后端。
void SecretBackendTest::legacySm4CiphertextIsStillReadable()
{
    const QString plain = QStringLiteral("legacy-口令");
    const QString cipher = sm4_encrypt_ecb(plain, SM4_KEY_SECRET);
    QVERIFY(!cipher.isEmpty());
    QVERIFY(cipher != plain);

    const auto back = app::SecretStore::unprotect(QStringLiteral("login/passwd"), cipher);
    QVERIFY(back.ok);
    QCOMPARE(back.value, plain);
}

// 别的平台保管的凭据：本机没有对应后端，必须说清楚原因，
// 而不是把乱码交给调用方。
void SecretBackendTest::foreignPlatformFormatIsRejectedWithReason()
{
    const app::SecretBackend *foreign = nullptr;
    for (const app::SecretBackend *backend : app::knownSecretBackends()) {
        if (backend->id() != QLatin1String("sm4-legacy") && !backend->isAvailable(nullptr)) {
            foreign = backend;
            break;
        }
    }
    QVERIFY(foreign != nullptr);
    if (!foreign) {
        return;
    }

    const auto back = app::SecretStore::unprotect(QStringLiteral("login/passwd"),
                                                   foreign->prefix() + QStringLiteral("Zm9v"));
    QVERIFY(!back.ok);
    QVERIFY(!back.error.isEmpty());
    QVERIFY(back.value.isEmpty());
}

// 坏掉的密文必须失败并给出原因，不能把乱码当成明文。
void SecretBackendTest::brokenCiphertextIsRejectedWithReason()
{
    const app::SecretBackend *backend = app::writableSecretBackend();
    QVERIFY(backend != nullptr);

    const auto back = app::SecretStore::unprotect(QStringLiteral("login/passwd"),
                                                   backend->prefix() + QStringLiteral("bm90LXZhbGlk"));
    QVERIFY(!back.ok);
    QVERIFY(!back.error.isEmpty());
    QVERIFY(back.value.isEmpty());
}

// 空明文就是"没有凭据"：不需要后端，也不产生密文。
void SecretBackendTest::emptyPlaintextNeedsNoBackend()
{
    const auto stored = app::SecretStore::protect(QStringLiteral("login/passwd"), QString());
    QVERIFY(stored.ok);
    QVERIFY(stored.value.isEmpty());

    const auto back = app::SecretStore::unprotect(QStringLiteral("login/passwd"), QString());
    QVERIFY(back.ok);
    QVERIFY(back.value.isEmpty());
}

void SecretBackendTest::repeatedProtectNeverLeavesGuardLocked()
{
    // 旧实现把 busyMutex 的释放绑在 postEvent 的 finished 上：超时或事件循环
    // 停止后不投递 → 守卫永久占用 → 后续 protect 全部失败（磁盘停留旧密码）。
    // 现在释放绑定在 worker 的 RAII 析构上，连续调用必须全部成功。
    for (int i = 0; i < 30; ++i) {
        const auto stored = app::SecretStore::protect(
            QStringLiteral("login/passwd"), QStringLiteral("plain-%1").arg(i));
        QVERIFY2(stored.ok, qPrintable(stored.error));
    }
    // 退出期 drain：无在途任务时应立即返回，不卡死。
    app::SecretStore::waitForPending();
    const auto back = app::SecretStore::unprotect(
        QStringLiteral("login/passwd"),
        app::SecretStore::protect(QStringLiteral("login/passwd"),
                                  QStringLiteral("after-drain")).value);
    QVERIFY(back.ok);
    QCOMPARE(back.value, QStringLiteral("after-drain"));
}

// H1：强制走 offload 路径——GUI 线程取得许可、worker 线程归还。旧 QMutex
// 实现是跨线程 unlock（未定义行为）；换成 QSemaphore 后，连续调用必须全部
// 成功，且退出 drain 之后仍能写入。
void SecretBackendTest::offloadedProtectReleasesGuardFromWorker()
{
    static BlockingTestBackend blockingBackend;
    app::setWritableBackendOverrideForTesting(&blockingBackend);
    const QString key = QStringLiteral("login/passwd");
    for (int i = 0; i < 3; ++i) {
        const QString plain = QStringLiteral("offloaded-%1").arg(i);
        const auto stored = app::SecretStore::protect(key, plain);
        QVERIFY2(stored.ok, qPrintable(stored.error));
        const auto back = app::SecretStore::unprotect(key, stored.value);
        QVERIFY2(back.ok, qPrintable(back.error));
        QCOMPARE(back.value, plain);
    }
    app::SecretStore::waitForPending();
    const auto after = app::SecretStore::protect(key, QStringLiteral("after-offload"));
    QVERIFY2(after.ok, qPrintable(after.error));
    app::setWritableBackendOverrideForTesting(m_memoryBackend);
}

// P3-10：多个工作线程同时 protect/unprotect，全部应成功；QtConcurrent 的
// 在途任务由 SecretStore 自己的 RAII 守卫释放，不依赖测试事件循环。
void SecretBackendTest::concurrentProtectRoundTrips()
{
    std::atomic<int> failures{0};
    QVector<QFuture<void>> futures;
    futures.reserve(12);
    for (int i = 0; i < 12; ++i) {
        futures.append(QtConcurrent::run([&failures, i]() {
            const QString key = QStringLiteral("login/passwd");
            const QString plain = QStringLiteral("concurrent-%1").arg(i);
            const auto stored = app::SecretStore::protect(key, plain);
            if (!stored.ok) {
                failures.fetch_add(1);
                return;
            }
            const auto back = app::SecretStore::unprotect(key, stored.value);
            if (!back.ok || back.value != plain) {
                failures.fetch_add(1);
            }
        }));
    }
    for (QFuture<void> &future : futures) {
        future.waitForFinished();
    }
    QCOMPARE(failures.load(), 0);
    app::SecretStore::waitForPending();
}

// P3-10：退出前 drain 之后仍能写入——上一轮若把守卫悬在 postEvent 上，
// 这里会拿到“凭据服务正忙”。与 repeatedProtect 的区别是显式模拟退出边界。
void SecretBackendTest::protectWorksAfterExitDrain()
{
    const QString key = QStringLiteral("login/passwd");
    const auto stored = app::SecretStore::protect(key, QStringLiteral("before-drain"));
    QVERIFY2(stored.ok, qPrintable(stored.error));
    app::SecretStore::waitForPending();

    const auto after = app::SecretStore::protect(key, QStringLiteral("after-drain"));
    QVERIFY2(after.ok, qPrintable(after.error));
    const auto back = app::SecretStore::unprotect(key, after.value);
    QVERIFY(back.ok);
    QCOMPARE(back.value, QStringLiteral("after-drain"));
}

// GUILESS：提供 QCoreApplication 的事件循环。stub 是同步后端，正常不启用
// offload；但保留事件循环可避免任何 Qt 内部（定时器/信号槽排队）在 APPLESS
// 下报 "QEventLoop: Cannot be used without QCoreApplication"。
QTEST_GUILESS_MAIN(SecretBackendTest)

#include "tst_secret.moc"
