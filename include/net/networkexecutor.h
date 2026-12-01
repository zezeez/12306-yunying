#ifndef NET_NETWORKEXECUTOR_H
#define NET_NETWORKEXECUTOR_H

#include <QObject>

#include <functional>

namespace net {

// 网络线程的调度器：把一次网络域操作投递到它所在的线程。
//
// 它只做两件事：投递（含"已在网络线程就直接执行"）与关停门闩（关停后拒绝新任务）。
// 跨线程读配置的安全边界也在这里：投递前先让界面线程把活配置发布成不可变快照，
// 网络线程只读快照。此前这三件事混在 NetHelper::post() 里，界面因此必须持有
// 整个 NetHelper 才能发命令；拆出来之后，界面只需要这一个对象。
class NetworkExecutor : public QObject
{
    Q_OBJECT
public:
    explicit NetworkExecutor(QObject *parent = nullptr);

    // 当前线程已是本对象所在线程时直接执行，否则排队投递。
    void post(std::function<void()> fn);

    // 关停门闩：之后投递进来的任务全部丢弃并告警（协议对象可能已经析构）。
    void markShutdown();
    bool isShutdown() const { return m_shutdown; }

private:
    bool m_shutdown = false;
};

} // namespace net

#endif // NET_NETWORKEXECUTOR_H
