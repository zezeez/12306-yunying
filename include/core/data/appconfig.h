#ifndef CORE_DATA_APPCONFIG_H
#define CORE_DATA_APPCONFIG_H

#include "core/data/configdata.h"

#include <QCoreApplication>
#include <QDebug>
#include <QReadWriteLock>
#include <QThread>

#include <memory>

// 配置有两种形态：
//  - data()：界面线程读写的活对象，所有界面侧修改都落在这里；
//  - snapshot()：任意线程可读的不可变快照，网络线程只认这一份。
//
// 跨线程共享同一个 ConfigData 是数据竞争：它的字段是裸 QString/QVector，
// 界面一边赋值、网络线程一边读取，读到的是半更新状态甚至已释放的底层数据。
// 因此跨线程可见的配置一律以 ConfigSnapshot 传递：界面每次投递任务前发布一份新快照，
// 网络侧只读快照，界面随后怎么改活对象都不会影响已发布的这份。
//
// 注意：不要把 snapshot() 返回的引用存起来长期使用。每次调用都可能拿到新对象，
// 需要连续读多个字段时请自己持有一份 ConfigSnapshot，再通过它的 operator-> 访问。
class AppConfig
{
public:
    using ConfigSnapshot = std::shared_ptr<const ConfigData>;

    static AppConfig &instance()
    {
        static AppConfig config;
        return config;
    }

    // 仅界面线程使用：读取或修改活配置。
    ConfigData &data()
    {
        return configData;
    }

    // 任意线程可用：取当前快照，返回的 shared_ptr 在被持有期间保证对象存活。
    ConfigSnapshot snapshot() const
    {
        QReadLocker locker(&snapshotLock);
        return publishedSnapshot;
    }

    // 配置写入的唯一落点：ConfigStore::setValue() 落盘后会回调这里，
    // 把内存活对象按 schema 重新装载并发布新快照。界面侧因此不需要再手工
    // "改 data() 字段 + 另写一份 ConfigStore" —— 那种双写正是内存/落盘漂移的来源。
    void reloadFromStore()
    {
        configData.loadFromStore();
        publish();
    }

    // ConfigStore 写盘后的回调入口。没有实例（单测直接构造 ConfigStore）时是空操作。
    static void notifyStoreWrite()
    {
        if (s_instance == nullptr) {
            return;
        }
        if (QCoreApplication::instance() != nullptr
            && QThread::currentThread() != QCoreApplication::instance()->thread()) {
            // 非界面线程写配置不会重建快照：快照只由界面线程发布。
            qWarning("config written from a non-GUI thread; snapshot not republished");
            return;
        }
        s_instance->reloadFromStore();
    }

    // 仅界面线程调用：把活配置深拷贝成新快照发布。
    // NetHelper::post() 在跨线程投递任务前会先调用它，所以网络线程一旦开始处理任务，
    // 至少能看到"投递那一刻"的配置；此后界面若再改并投递新任务，网络侧下一次读取
    // 会取到更新的一份快照（仍是不可变对象，所以任何时候都不会读到半更新状态）。
    //
    // 深拷贝会读 configData 的所有字段，必须与界面线程的写入互斥，所以这里把
    // "只在界面线程调用"从注释升级成断言；没有 QCoreApplication 的场景（单测里
    // 直接构造 AppConfig）不做限制。
    void publish()
    {
        Q_ASSERT(QCoreApplication::instance() == nullptr ||
                 QThread::currentThread() == QCoreApplication::instance()->thread());
        ConfigSnapshot next = std::make_shared<const ConfigData>(configData);
        {
            QWriteLocker locker(&snapshotLock);
            publishedSnapshot.swap(next);
        }
    }

private:
    AppConfig()
    {
        s_instance = this;
        configData.loadFromStore();
        publishedSnapshot = std::make_shared<const ConfigData>(configData);
    }

    static AppConfig *s_instance;
    ConfigData configData;
    mutable QReadWriteLock snapshotLock;
    ConfigSnapshot publishedSnapshot;
};

inline AppConfig *AppConfig::s_instance = nullptr;

#endif // CORE_DATA_APPCONFIG_H
