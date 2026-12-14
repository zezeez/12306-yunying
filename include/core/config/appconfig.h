#ifndef CORE_DATA_APPCONFIG_H
#define CORE_DATA_APPCONFIG_H

#include "core/config/configdata.h"

#include <QCoreApplication>
#include <QDebug>
#include <QReadWriteLock>
#include <QThread>

#include <atomic>
#include <memory>

class QTimer;

// 配置有两种形态：
//  - data()：界面线程读写的活对象，所有界面侧修改都落在这里（仅界面线程可访问，有断言）；
//  - snapshot()：任意线程可读的不可变快照，网络线程只认这一份。
//
// 跨线程共享同一个 ConfigData 是数据竞争：它的字段是裸 QString/QVector，
// 界面一边赋值、网络线程一边读取，读到的是半更新状态甚至已释放的底层数据。
// 因此跨线程可见的配置一律以 ConfigSnapshot 传递。
//
// 写入路径（与 core::ConfigStore 的契约配套）：
//   ConfigStore::setValue() → 写 QSettings → ConfigData::setValue() 更新活对象
//   → touch() 安排提交 → 300ms 后 commitNow()：整份模型 saveToStore() + publish() 一次快照。
// 「去抖」的准确含义是：300ms 内 N 次 setValue 只触发一次 commitNow()/一次 publish()
// （即一次 saveToStore 循环、末尾一次显式 sync）；但这 N 次 setValue 各自都会立即写
// QSettings 并 sync —— QSettings 的写入是逐次落盘的，去抖省的是「整份模型重写 +
// 快照发布」，不是「磁盘写入次数」。commitNow() 的 saveToStore() 末尾统一 sync 一次，
// 不再让每个栈上 ConfigStore 析构各自刷盘。
// 两次提交之间快照仍可能落后于活对象，所以跨线程投递命令前会调 ensureFresh()：
// 它按版本号判断，活对象没变就直接复用已发布的 shared_ptr（COW），不产生深拷贝。
class AppConfig
{
public:
    using ConfigSnapshot = std::shared_ptr<const ConfigData>;

    static AppConfig &instance();

    // 未构造时返回 false。ConfigStore 用它判断"要不要同步内存模型"：
    // 单测里只构造 ConfigStore、没有 AppConfig，就退化成纯持久化行为。
    static bool instanceExists();

    // 任意线程可用：当前是否界面线程。QCoreApplication 未建立时（纯单测）
    // 以首次调用线程为界面线程；其他线程一律拒绝，避免绕过"仅 GUI"断言（A6）。
    static bool isGuiThread();

    // 写入抑制：原来放在 ConfigStore 的 thread_local 里，但活模型是全局单例，
    // 抑制状态必须与它同生命周期、对所有线程可见，否则「某线程持有 guard、另一线程
    // 写配置」会出现一半被抑制一半落盘。计数化支持嵌套 guard。
    static void beginWriteSuspend();
    static void endWriteSuspend();
    static bool isWriteSuspended();

    // 仅界面线程：这个键此刻是否允许写入磁盘。
    // 取消"记住密码"后用户名/密码只能留在内存里供本次登录使用；判定放在写入口，
    // 不依赖 300ms 后整份提交的删除——那段窗口里崩溃/强杀会残留密文。
    // 没有活模型（纯持久化单测）时一律允许，保持 ConfigStore 的独立行为。
    static bool isPersistableKey(const QString &key);

    // 仅界面线程使用：读取或修改活配置。非界面线程调用是编程错误。
    // 这里是 release 也必须生效的护栏：Q_ASSERT 在 release 下会被裁掉，
    // 若继续返回活对象引用，调用方就会与界面线程的写入构成数据竞争。
    ConfigData &data()
    {
        Q_ASSERT(isGuiThread());
        if (!isGuiThread()) {
            qFatal("AppConfig::data() called from a non-GUI thread");
        }
        return configData;
    }

    // 读路径专用的活模型访问器（评审 H5）：非 GUI 线程返回 nullptr，绝不
    // qFatal。ConfigStore::value() 在写挂起窗口、isPersistableKey() 都可能
    // 从非 GUI 触达活模型；过去它们直接走 data()，一个未来 net helper 在
    // 挂起窗口读一次配置就会让整个进程 abort，且现场离根因很远。
    // 返回空指针时调用方回落到磁盘/已发布快照，行为显式且安全。
    static const ConfigData *liveDataForRead();

    // 任意线程可用：取当前快照，返回的 shared_ptr 在被持有期间保证对象存活。
    ConfigSnapshot snapshot() const
    {
        QReadLocker locker(&snapshotLock);
        return publishedSnapshot;
    }

    // 仅界面线程调用：把活配置深拷贝成新快照发布（无条件）。
    void publish();

    // 仅界面线程调用：确保快照反映当前活对象。版本号未变时直接返回，
    // 复用已有的 shared_ptr<const ConfigData>；变过才 publish() 一次。
    // 跨线程投递命令的边界用它，避免每次投递都全量深拷贝整份配置模型。
    void ensureFresh();

    // 活模型被改写时打一个版本标记。仅界面线程调用；AppConfig 尚未构造时
    // （单测直接构造 ConfigData 夹具）是安全的空操作。
    // 凡绕过 ConfigStore 直接改活对象的入口都必须调它，否则 COW 会误判"配置没变"。
    static void noteModelMutation();

    // 读取当前活模型版本号（仅界面线程，R2-H2 用于嵌套写入守卫）。
    // ConfigStore::setValue() 在 secret 保护前记录版本、返回后再读一次：
    // 版本变了说明嵌套事件循环里又有更新的输入改写了模型，此时本帧的旧
    // 明文/旧密文不得回写，否则会把逐字输入截断成首字符。
    // 无实例（纯 ConfigData 单测）或非界面线程返回 0，表示不参与守卫。
    static quint64 currentRevision();

    // 安排一次去抖提交：300ms 内的多次调用只触发一次 saveToStore()+publish()。
    void touch();

    // 立即提交（程序退出前、或没有事件循环时）。
    void commitNow();

    // ConfigStore::setValue() 的唯一回调（core::ConfigStore 调用，不对外发布 API）：
    // 同步模型，并在 scheduleCommit 为 true 时安排一次去抖提交。只有模型确实持有
    // 该键并完成赋值时才返回 true；返回 false 时调用方必须自行立即 sync。
    // 界面初始化期间传 false：模型要跟上控件初值，但不能安排提交，否则打开设置页
    // 就会写盘。
    static bool noteExternalWrite(const QString &key, const QVariant &value,
                                  bool scheduleCommit = true);

private:
    AppConfig();
    ~AppConfig();

    AppConfig(const AppConfig &) = delete;
    AppConfig &operator=(const AppConfig &) = delete;

    // T5：原子指针。虽然当前只在界面线程构造、网络线程只读，线程创建/销毁
    // 提供了 happens-before；但用原子把这条契约写进类型，未来把配置访问挪到
    // 线程池也不会变成 UB。
    static std::atomic<AppConfig *> s_instance;
    // 独立于实例存在：guard 可能在 AppConfig 构造前（loadFromStore）就生效。
    static std::atomic<int> s_writeSuspends;

    ConfigData configData;
    mutable QReadWriteLock snapshotLock;
    ConfigSnapshot publishedSnapshot;
    QTimer *commitTimer;

    // 版本号 COW：活对象每被改写一次 revision 自增；publishedRevision 记录
    // 已发布快照对应的版本。两者都只在界面线程比较/推进，revision 用原子量
    // 是为了让"活对象写入口"的标记动作本身不依赖调用顺序的可见性。
    std::atomic<quint64> m_revision{0};
    quint64 m_publishedRevision = 0;

    // 提交重入护栏（评审 H2）：saveToStore() 里的秘密编解码可能跑嵌套事件循环，
    // 期间用户操作/去抖定时器会再次进入 commitNow()。嵌套的那一次只标记 pending，
    // 外层提交结束后补一次，避免在外层 saveToStore() 的循环中重入写同一份模型。
    // 两者都只由界面线程读写。
    bool m_committing = false;
    bool m_commitPending = false;
};

#endif // CORE_DATA_APPCONFIG_H
