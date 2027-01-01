#include "core/config/appconfig.h"

#include <QTimer>

#include "core/config/config_keys.h"
#include "core/config/config_store.h"

std::atomic<AppConfig *> AppConfig::s_instance{nullptr};
std::atomic<int> AppConfig::s_writeSuspends{0};

namespace {

constexpr int kCommitDelayMs = 300;

bool onGuiThread()
{
    QCoreApplication *app = QCoreApplication::instance();
    if (app != nullptr) {
        return QThread::currentThread() == app->thread();
    }
    // 纯逻辑单测里没有 QCoreApplication。失效场景：让任意线程都返回 true，
    // 辅助线程因此能绕过所有"仅 GUI"断言。现在把首次调用线程记为界面线程，
    // 其余线程一律拒绝；C++11 保证这个静态局部变量只初始化一次。
    // 存线程 id（Qt::HANDLE，值语义）而非 QThread* 裸指针。
    // 裸指针在首个调用线程退出、QThread 对象销毁后悬空，地址复用还会让新线程
    // 被误判为 GUI；线程 id 是不解引用的标识值，无悬空风险。
    static const Qt::HANDLE noAppGuiThreadId = QThread::currentThreadId();
    return QThread::currentThreadId() == noAppGuiThreadId;
}

}

AppConfig::AppConfig()
    : commitTimer(nullptr)
{
    // 先完成加载与快照发布，最后再发布单例指针——非 DPAPI 后端构造期
    // 若有嵌套事件循环，早发布会让观察者拿到半初始化实例。
    configData.loadFromStore();
    publishedSnapshot = std::make_shared<const ConfigData>(configData);
    // loadFromStore() 可能经过会标记版本的入口，这里把已发布版本对齐到当前值，
    // 否则第一次 ensureFresh() 会白做一次深拷贝。
    m_publishedRevision = m_revision.load(std::memory_order_relaxed);

    // 去抖提交用的单次定时器。没有 QCoreApplication（单测直接构造）时不建：
    // 那种场景下 commitNow() 会走同步路径。
    if (QCoreApplication::instance() != nullptr) {
        commitTimer = new QTimer();
        commitTimer->setSingleShot(true);
        commitTimer->setInterval(kCommitDelayMs);
        QObject::connect(commitTimer, &QTimer::timeout, commitTimer, [this]() { commitNow(); });
    }
    // 构造完成后才发布单例。
    s_instance = this;
}

AppConfig::~AppConfig()
{
    delete commitTimer;
    commitTimer = nullptr;
    if (s_instance.load(std::memory_order_relaxed) == this) {
        s_instance.store(nullptr, std::memory_order_release);
    }
}

AppConfig &AppConfig::instance()
{
    static AppConfig config;
    return config;
}

bool AppConfig::instanceExists()
{
    return s_instance.load(std::memory_order_acquire) != nullptr;
}

const ConfigData *AppConfig::liveDataForRead()
{
    // 活模型只归界面线程；非 GUI 返回空指针，让调用方显式回落，
    // 而不是走到 data() 的 qFatal 把进程中止。
    AppConfig *live = s_instance.load(std::memory_order_acquire);
    if (!isGuiThread() || !live) {
        return nullptr;
    }
    return &live->configData;
}

bool AppConfig::isPersistableKey(const QString &key)
{
    if (!instanceExists()) {
        return true;
    }
    if (key != QLatin1String(core::kLoginPasswd) &&
        key != QLatin1String(core::kLoginUsername) &&
        key != QLatin1String(core::kEmailNotifyAuthCode) &&
        key != QLatin1String(core::kWxNotifySendKey) &&
        key != QLatin1String(core::kWebhookNotifyUrl)) {
        return true;
    }
    // 非 GUI 线程不能读活模型：这里只判对应"记住"开关，无法读取时按可持久化
    // 处理，把决定权留给真正持有活模型的 GUI 写入路径。绝不触达 data() 的 qFatal。
    const ConfigData *live = liveDataForRead();
    return live == nullptr ? true : live->isSecretPersistable(key);
}

bool AppConfig::isGuiThread()
{
    return onGuiThread();
}

void AppConfig::beginWriteSuspend()
{
    s_writeSuspends.fetch_add(1, std::memory_order_relaxed);
}

void AppConfig::endWriteSuspend()
{
    // 计数由 guard 的构造/析构配对维护；这里不做下溢断言，
    // 因为异常路径下 guard 可能未构造成功就析构。
    s_writeSuspends.fetch_sub(1, std::memory_order_relaxed);
}

bool AppConfig::isWriteSuspended()
{
    return s_writeSuspends.load(std::memory_order_relaxed) > 0;
}

void AppConfig::publish()
{
    Q_ASSERT(onGuiThread());
    if (!onGuiThread()) {
        // release 下 Q_ASSERT 消失，绝不能在这儿无锁深拷贝只有界面线程可写的活对象：
        // QWriteLocker 只保护快照指针的 swap，保护不了 configData 本身。
        qWarning() << "AppConfig::publish() refused from a non-GUI thread";
        return;
    }
    ConfigSnapshot next = std::make_shared<const ConfigData>(configData);
    {
        QWriteLocker locker(&snapshotLock);
        publishedSnapshot.swap(next);
    }
    m_publishedRevision = m_revision.load(std::memory_order_relaxed);
}

void AppConfig::ensureFresh()
{
    Q_ASSERT(onGuiThread());
    if (!onGuiThread()) {
        // 版本计数是非原子的普通成员，非界面线程连读都不能读。
        qWarning() << "AppConfig::ensureFresh() refused from a non-GUI thread";
        return;
    }
    // 活对象与这两个版本计数都只由界面线程触碰，比较与发布之间不会被插入写入，
    // 因此「版本相同 → 快照一定就是活对象」这个推断成立。
    if (m_publishedRevision == m_revision.load(std::memory_order_relaxed)) {
        return;
    }
    publish();
}

void AppConfig::noteModelMutation()
{
    AppConfig *live = s_instance.load(std::memory_order_acquire);
    if (live == nullptr) {
        // 单测里可能只构造 ConfigData 夹具，没有 AppConfig 单例。
        return;
    }
    live->m_revision.fetch_add(1, std::memory_order_relaxed);
}

quint64 AppConfig::currentRevision()
{
    // 版本计数只由界面线程读写；非界面线程不参与守卫，返回 0 表示"不可用"。
    if (!isGuiThread()) {
        return 0;
    }
    AppConfig *live = s_instance.load(std::memory_order_acquire);
    return live == nullptr ? 0 : live->m_revision.load(std::memory_order_relaxed);
}

void AppConfig::touch()
{
    // 活模型与提交定时器都只属于界面线程。非界面线程调用必须拒绝，
    // 不能退化成 commitNow() 去跨线程读 configData。
    if (!onGuiThread()) {
        qWarning() << "AppConfig::touch() refused from a non-GUI thread";
        return;
    }
    if (commitTimer != nullptr) {
        // start() 会重启计时，连续写入自然合并成一次提交。
        commitTimer->start();
        return;
    }
    commitNow();
}

void AppConfig::commitNow()
{
    // 与 touch() 同一道护栏：退出前的最后一次提交也在界面线程，
    // 非界面线程调用只可能是编程错误。
    if (!onGuiThread()) {
        qWarning() << "AppConfig::commitNow() refused from a non-GUI thread";
        return;
    }
    // 重入护栏：saveToStore() 里的秘密编解码在 GUI 线程跑嵌套事件
    // 循环，期间的用户操作/去抖定时器可能再次进到这里。重入时不再开一轮
    // saveToStore()（那会在外层循环中途重写同一份模型），只标记 pending。
    if (m_committing) {
        m_commitPending = true;
        return;
    }
    if (commitTimer != nullptr) {
        commitTimer->stop();
    }
    m_committing = true;
    // saveToStore() 在秘密编码路径会跑嵌套 GUI 事件循环。
    // 提交期间挂起外部写入，嵌套循环里被触发的 setValue 只更新活模型、
    // 不另起 QSettings 写盘、也不打断正在进行的整份搬运——避免两份写操作
    // 交错导致磁盘与模型不一致。写挂起随本次提交结束自动解除。
    {
        core::ConfigStore::ConfigWriteGuard guard;
        configData.saveToStore();
    }
    publish();
    m_committing = false;
    // 嵌套期间确实又有写入（被 guard 收进活模型）：外层已收口，补一次完整
    // 提交把增量落盘。补提交期间若再遇嵌套写入仍会标记 pending，但那对应
    // 新一轮用户输入，不是同一轮写入的自激——嵌套循环结束即不再有新写入。
    if (m_commitPending) {
        m_commitPending = false;
        commitNow();
    }
}

bool AppConfig::noteExternalWrite(const QString &key, const QVariant &value, bool scheduleCommit)
{
    AppConfig *live = s_instance.load(std::memory_order_acquire);
    if (live == nullptr) {
        return false;
    }
    if (!onGuiThread()) {
        // 第二道防线：ConfigStore::setValue() 已在写盘前拒绝非 GUI 写入，
        // 正常路径不会走到这里。保留检查是为了防止有人绕过 store 直接调本函数。
        qWarning() << "config key" << key << "written from a non-GUI thread -model not updated";
        return false;
    }
    // 只有模型确实持有该键并完成赋值，才算"已处理"。历史模式布尔、界面自有键
    // 等 set 为空的键返回 false，ConfigStore 会直接落盘。
    if (!live->configData.setValue(key, value)) {
        return false;
    }
    // 活对象已变：打版本标记，让下一次跨线程投递前的 ensureFresh() 重新发布快照。
    live->m_revision.fetch_add(1, std::memory_order_relaxed);
    // 提交进行中（嵌套事件循环里被 ConfigWriteGuard 收进来的写入）：模型改了，
    // 但这一轮 saveToStore 可能已经读过或即将读这个键，磁盘未必反映新值。
    // 标记 pending，让外层 commitNow 收口后补一次完整提交，避免只改内存不落盘。
    if (live->m_committing) {
        live->m_commitPending = true;
    }
    if (scheduleCommit) {
        live->touch();
    }
    return true;
}
