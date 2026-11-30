#ifndef CORE_DATA_APPCONFIG_H
#define CORE_DATA_APPCONFIG_H

#include "core/data/configdata.h"

#include <QReadWriteLock>

#include <memory>

// 配置有两种形态：
//  - data()：界面线程读写的活对象，所有界面侧修改都落在这里；
//  - snapshot()：任意线程可读的不可变快照，网络线程只认这一份。
//
// 跨线程共享同一个 ConfigData 是数据竞争：它的字段是裸 QString/QVector，
// 界面一边赋值、网络线程一边读取，读到的是半更新状态甚至已释放的底层数据。
// 因此跨线程可见的配置一律以 ConfigSnapshot 传递：界面每次投递任务前发布一份新快照，
// 网络侧只读快照，界面随后怎么改活对象都不会影响已发布的这份。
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

    // 只读便捷入口：返回本线程最近一次取到的快照内容。
    // 引用在本线程下一次调用 snapshotRef() 之前一直有效，因此可以安全地连续读取
    // 多个字段（如 config().a && config().b）；注意生命周期只到下次取快照为止，
    // 不要把引用存进成员或跨调用保存。
    const ConfigData &snapshotRef() const
    {
        thread_local ConfigSnapshot cached;
        cached = snapshot();
        return *cached;
    }

    // 仅界面线程调用：把活配置深拷贝成新快照发布。
    // NetHelper::post() 在跨线程投递任务前会先调用它，所以网络线程一旦开始处理任务，
    // 至少能看到"投递那一刻"的配置；此后界面若再改并投递新任务，网络侧下一次读取
    // 会取到更新的一份快照（仍是不可变对象，所以任何时候都不会读到半更新状态）。
    void publish()
    {
        ConfigSnapshot next = std::make_shared<const ConfigData>(configData);
        {
            QWriteLocker locker(&snapshotLock);
            publishedSnapshot.swap(next);
        }
    }

private:
    AppConfig()
    {
        configData.loadFromStore();
        publishedSnapshot = std::make_shared<const ConfigData>(configData);
    }

    ConfigData configData;
    mutable QReadWriteLock snapshotLock;
    ConfigSnapshot publishedSnapshot;
};

#endif // CORE_DATA_APPCONFIG_H
