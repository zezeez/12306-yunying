#ifndef NET_ISUPPORTSERVICE_H
#define NET_ISUPPORTSERVICE_H

#include <QByteArray>
#include <QObject>
#include <cstdint>
#include <QString>
class QNetworkReply;
#include <QUrl>

#include "core/domain/station_directory.h"
#include "core/protocol/updateinfo.h"
#include "core/protocol/webhook.h"
#include "core/protocol/wxnotify.h"
#include "net/common/presentationmessages.h"

// 支撑域的界面入口：检查更新、IP 归属、微信通知、文件下载。
//
// app 层只依赖这个接口：QNetworkReply、临时文件登记、车站名落盘等传输细节
// 仍留在实现（SupportClient）里。信号定义在接口上，实现类直接 emit 继承来的
// 信号，界面因此不必为了 connect 而 include `net/support/supportclient.h`。
//
// 线程契约（调用点不再靠猜）：
// * 网络线程：所有命令入口（checkUpdate/downloadFile/cancelDownload/
// sendWxNotify/queryWxNotifyStatus 等）。界面必须经 NetworkExecutor::post
// 投递；实现内每个入口都有 requireNetworkThread 守卫，release 下跨线程
// 调用被拒绝（仅留诊断日志），不会静默执行。
// * 所有信号以 QueuedConnection 语义跨到界面线程（载荷是 core 值类型）。
class ISupportService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~ISupportService() override = default;

    virtual void checkUpdate() = 0;
    // roundId 由调用方冻结并随终态原样带回：取消后立即重开时，旧轮迟到回包
    // 不会作用到新一轮的落盘文件。
    virtual void downloadFile(const QString &fileUrl, quint64 roundId) = 0;
    virtual void cancelDownload() = 0;
    // requestId 由界面层分配并随回执原样带回：迟到回包只能影响发起它的那一轮。
    virtual void sendWxNotify(const QString &sendKey, const QString &msg,
                              quint64 requestId) = 0;
    virtual void queryWxNotifyStatus(const QString &pushId, const QString &readKey,
                                     quint64 requestId) = 0;
    // 通用 Webhook：把已经是 JSON 的载荷 POST 到用户填写的 URL。
    // 请求号由界面层分配并随回执原样带回，迟到回包只能影响发起它的那一轮。
    virtual void sendWebhook(const QString &url, const QByteArray &payload,
                             quint64 requestId) = 0;

signals:
    // 微信通知发送回执（是否受理、轮询用的凭据）。
    void wxNotifyReplyReceived(const core::WxNotifyReply &reply);
    // 微信通知发送状态（状态码与状态说明）。
    void wxNotifyStatusReceived(const core::WxNotifyStatus &status);
    // Webhook 投递回执（HTTP 状态与失败原因）。
    void webhookReplyReceived(const core::WebhookReply &reply);
    // 更新检查结果（无需更新 / 有新版本 / 检查出错）。
    void updateInfoReceived(const core::UpdateInfo &info);
    void downloadProgressInitialized(qint64 receivedBytes, qint64 lastTime);
    void downloadFailed(const QUrl &url, quint64 roundId);
    // 下载完成：给出落盘文件的路径与发起时冻结的轮次号。
    //
    // 失效场景：传的是整包内容（QByteArray）——更新包上百 MB 时，跨线程传一次
    // 就是一次同样大小的拷贝，接收方还要再写一遍盘。改成直接落盘：传输层
    // 把数据流写进文件，这里只交出路径。
    void downloadFinished(const QUrl &url, const QString &filePath, quint64 roundId);
    void downloadProgressUpdated(qint64 bytesReceived, qint64 bytesTotal);
    // 车站目录已就绪：正文在 net 层解析成 core 的值类型，app 只装 completer。
    // 传原始 QByteArray 会让 app 解析完再调 installStationDirectory 回灌 net，
    // 数据流方向倒置，两边还各存一份码表。
    void stationNamesReceived(const StationDirectory &directory);
    // 首次拉取车站目录失败必须发布事实，界面才能提示并提供重试。
    void stationNamesFetchFailed(const QString &reason);
    // 经停提醒已产生：只给事实值与原始链接；标题、正文、图标由 app 层拼装。
    void midStationNotificationReady(const net::MidStationNotice &notice, const QUrl &url);
};

#endif // NET_ISUPPORTSERVICE_H
