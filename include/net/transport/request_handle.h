#ifndef NET_TRANSPORT_REQUEST_HANDLE_H
#define NET_TRANSPORT_REQUEST_HANDLE_H

#include <QPointer>

#include <functional>
#include <memory>

class QNetworkReply;

namespace net::http {

// 一次逻辑请求（含重定向链）的"当前活动 reply"句柄。
//
// 重定向是异步发生的：send() 同步返回的只是首发 reply，3xx 之后真正还在跑的
// 是重放出来的新 reply。若取消只 abort 首发 reply，重放请求会继续在网络上跑，
// 它的迟到回包还会污染下一轮查询（评审 H1）。
//
// 这个句柄随 HttpRequest 按 shared_ptr 在重放链中传递；每发出一跳，send() 就
// 把句柄更新为那一跳的 reply。取消时通过 abortActive() 命中的永远是真正活动
// 的 reply。只在网络线程内读写。
class RequestHandle
{
public:
    void setActiveReply(QNetworkReply *reply);
    QPointer<QNetworkReply> activeReply() const;
    void clear();
    void abortActive();
    // 重定向链每换一跳都会回调：调用方可把进度信号转发到当前活动 reply。
    void setHopWatcher(std::function<void(QNetworkReply *)> watcher);

private:
    QPointer<QNetworkReply> m_active;
    std::function<void(QNetworkReply *)> m_hopWatcher;
};

using RequestHandlePtr = std::shared_ptr<RequestHandle>;

} // namespace net::http

#endif // NET_TRANSPORT_REQUEST_HANDLE_H
