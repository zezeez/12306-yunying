#include "net/transport/networkexecutor.h"

#include "core/config/appconfig.h"

#include <QDebug>
#include <QMetaObject>
#include <QThread>

#include <utility>

namespace net {

NetworkExecutor::NetworkExecutor(QObject *parent)
    : QObject(parent)
{
}

void NetworkExecutor::post(std::function<void()> fn)
{
    if (m_shutdown) {
        // 关停之后协议对象已经 delete：排队进来的工作单元只会踩空指针。
        qWarning() << "post() after shutdown ignored";
        return;
    }
    if (QThread::currentThread() == thread()) {
        // 已经在网络线程：调用方就是网络侧任务，配置快照与它读的是同一份，无需再发布。
        fn();
        return;
    }
    // 投递前发布一份新快照：界面线程在此把活配置深拷贝成不可变对象，网络线程只读快照。
    // 之后界面改的是活对象，两边不再共享同一份数据，跨线程读写同一对象的竞争消失。
    AppConfig::instance().publish();
    QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
}

void NetworkExecutor::markShutdown()
{
    m_shutdown = true;
}

} // namespace net
