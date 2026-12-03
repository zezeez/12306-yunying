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
// 两次提交之间快照仍可能落后于活对象，所以 NetworkExecutor::post() 投递前会主动 publish()。
class AppConfig
{
public:
    using ConfigSnapshot = std::shared_ptr<const ConfigData>;

    static AppConfig &instance();

    // 未构造时返回 false。ConfigStore 用它判断"要不要同步内存模型"：
    // 单测里只构造 ConfigStore、没有 AppConfig，就退化成纯持久化行为。
    static bool instanceExists();

    // 任意线程可用：当前是否界面线程。QCoreApplication 未建立时（纯单测）按界面线程处理。
    static bool isGuiThread();

    // 写入抑制：原来放在 ConfigStore 的 thread_local 里，但活模型是全局单例，
    // 抑制状态必须与它同生命周期、对所有线程可见，否则「某线程持有 guard、另一线程
    // 写配置」会出现一半被抑制一半落盘。计数化支持嵌套 guard。
    static void beginWriteSuspend();
    static void endWriteSuspend();
    static bool isWriteSuspended();

    // 仅界面线程使用：读取或修改活配置。非界面线程调用是编程错误。
    ConfigData &data()
    {
        Q_ASSERT(QCoreApplication::instance() == nullptr ||
                 QThread::currentThread() == QCoreApplication::instance()->thread());
        return configData;
    }

    // 任意线程可用：取当前快照，返回的 shared_ptr 在被持有期间保证对象存活。
    ConfigSnapshot snapshot() const
    {
        QReadLocker locker(&snapshotLock);
        return publishedSnapshot;
    }

    // 仅界面线程调用：把活配置深拷贝成新快照发布。
    // NetworkExecutor::post() 在跨线程投递任务前会先调用它，所以网络线程一旦开始处理任务，
    // 至少能看到"投递那一刻"的配置。
    void publish();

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

    static AppConfig *s_instance;
    // 独立于实例存在：guard 可能在 AppConfig 构造前（loadFromStore）就生效。
    static std::atomic<int> s_writeSuspends;

    ConfigData configData;
    mutable QReadWriteLock snapshotLock;
    ConfigSnapshot publishedSnapshot;
    QTimer *commitTimer;
};

#endif // CORE_DATA_APPCONFIG_H
