#ifndef CORE_DATA_APPCONFIG_H
#define CORE_DATA_APPCONFIG_H

#include "core/data/configdata.h"

#include <QCoreApplication>
#include <QDebug>
#include <QReadWriteLock>
#include <QThread>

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
//   ConfigStore::setValue() → ConfigData::setValue() 更新活对象 → touch() 安排提交
//   → 300ms 后 commitNow()：整份模型 saveToStore() 落盘 + publish() 发布一次快照。
// 提交是去抖的：连续改 N 个设置项只落一次盘、只发布一次快照；而在两次提交之间，
// 快照仍可能落后于活对象，所以 NetworkExecutor::post() 投递任务前会主动 publish() 一次。
class AppConfig
{
public:
    using ConfigSnapshot = std::shared_ptr<const ConfigData>;

    static AppConfig &instance();

    // 未构造时返回 false。ConfigStore 用它判断"要不要同步内存模型"：
    // 单测里只构造 ConfigStore、没有 AppConfig，就退化成纯持久化行为。
    static bool instanceExists();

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

    ConfigData configData;
    mutable QReadWriteLock snapshotLock;
    ConfigSnapshot publishedSnapshot;
    QTimer *commitTimer;
};

#endif // CORE_DATA_APPCONFIG_H
