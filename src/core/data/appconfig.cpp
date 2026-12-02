#include "core/data/appconfig.h"

#include <QTimer>

AppConfig *AppConfig::s_instance = nullptr;

namespace {

constexpr int kCommitDelayMs = 300;

bool onGuiThread()
{
    QCoreApplication *app = QCoreApplication::instance();
    return app == nullptr || QThread::currentThread() == app->thread();
}

}

AppConfig::AppConfig()
    : commitTimer(nullptr)
{
    s_instance = this;
    configData.loadFromStore();
    publishedSnapshot = std::make_shared<const ConfigData>(configData);

    // 去抖提交用的单次定时器。没有 QCoreApplication（单测直接构造）时不建：
    // 那种场景下 commitNow() 会走同步路径。
    if (QCoreApplication::instance() != nullptr) {
        commitTimer = new QTimer();
        commitTimer->setSingleShot(true);
        commitTimer->setInterval(kCommitDelayMs);
        QObject::connect(commitTimer, &QTimer::timeout, commitTimer, [this]() { commitNow(); });
    }
}

AppConfig::~AppConfig()
{
    delete commitTimer;
    commitTimer = nullptr;
    if (s_instance == this) {
        s_instance = nullptr;
    }
}

AppConfig &AppConfig::instance()
{
    static AppConfig config;
    return config;
}

bool AppConfig::instanceExists()
{
    return s_instance != nullptr;
}

void AppConfig::publish()
{
    Q_ASSERT(onGuiThread());
    ConfigSnapshot next = std::make_shared<const ConfigData>(configData);
    {
        QWriteLocker locker(&snapshotLock);
        publishedSnapshot.swap(next);
    }
}

void AppConfig::touch()
{
    if (commitTimer != nullptr && onGuiThread()) {
        // start() 会重启计时，连续写入自然合并成一次提交。
        commitTimer->start();
        return;
    }
    commitNow();
}

void AppConfig::commitNow()
{
    if (commitTimer != nullptr) {
        commitTimer->stop();
    }
    configData.saveToStore();
    publish();
}

bool AppConfig::noteExternalWrite(const QString &key, const QVariant &value, bool scheduleCommit)
{
    if (s_instance == nullptr) {
        return false;
    }
    if (!onGuiThread()) {
        // 配置只由界面线程修改；网络线程误写时不动模型、也不重建快照。
        qWarning() << "config key" << key << "written from a non-GUI thread -model not updated";
        // 返回 false 让 ConfigStore 走立即 sync，至少不会假装"模型已同步"。
        return false;
    }
    // 只有模型确实持有该键并完成赋值，才算"已处理"。历史模式布尔、界面自有键
    // 等 set 为空的键返回 false，ConfigStore 会直接落盘。
    if (!s_instance->configData.setValue(key, value)) {
        return false;
    }
    if (scheduleCommit) {
        s_instance->touch();
    }
    return true;
}
