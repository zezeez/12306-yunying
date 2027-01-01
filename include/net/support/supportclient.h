#ifndef NET_SUPPORTCLIENT_H
#define NET_SUPPORTCLIENT_H

#include "core/flow/request_token.h"
#include "net/contracts/isupportservice.h"
#include "net/common/protocolclient.h"
#include "net/transport/request_handle.h"
#include <QObject>
#include <QString>
#include <QPointer>
#include <QList>
#include <QThreadPool>
#include <QtNetwork/QNetworkReply>
#include <QTemporaryFile>

class QNetworkReply;
class QByteArray;
class SessionData;
namespace core {
class LogBus;
}

// 支撑域：检查更新、下载、IP 归属、微信通知、车站名文件。
// 只借用传输、事件与日志，不持有协议状态；临时文件登记表由组合根注入。
class SupportClient : public ISupportService, public net::ProtocolClient
{
    Q_OBJECT
public:
    SupportClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                  SessionData &session);
    ~SupportClient() override;

    // 由组合根转交的事实发布入口：查票/经停域只给路径或数据，不反过来持有支撑域。
    // 本地缓存分支传路径：读盘 + 整表解析在线程池完成，不占用网络线程。
    void publishStationNamesFromFile(const QString &filePath);
    void publishNotification(const net::MidStationNotice &notice, const QUrl &url);

    // 车站名
    void getStationNameTxt();
    void getStationNameTxtReply(QNetworkReply *reply);
    // 静态，仅用 QFile/QSaveFile，可在工作线程调用（整表写盘不阻塞网络线程）。
    // 返回是否落盘成功；日志由网络线程的 watcher 回调输出，工作线程不捕获裸 LogBus*。
    static bool saveStationNameFile(const QString &fileName, const QByteArray &text);
    // 工作线程解析完成后，把结果经 QFutureWatcher 送回本对象所属的
    // 网络线程再 emit，避免在网络线程同步做整表解析 + 建目录写盘阻塞协议定时器。
    void emitStationNames(const StationDirectory &dir);

signals:
    // 本地缓存解析为空（坏响应/截断落盘）时通知组合根重新下载。
    void stationCacheInvalidated();

public:
    // 微信通知
    void sendWxNotify(const QString &sendKey, const QString &msg,
                      quint64 requestId) override;
    void sendWxNotifyReply(QNetworkReply *reply, quint64 requestId);
    void queryWxNotifyStatus(const QString &pushId, const QString &readKey,
                             quint64 requestId) override;
    void queryWxNotifyStatusReply(QNetworkReply *reply, quint64 requestId);

    // 通用 Webhook（JSON POST）
    void sendWebhook(const QString &url, const QByteArray &payload,
                     quint64 requestId) override;
    void sendWebhookReply(QNetworkReply *reply, quint64 requestId);

    // 检查更新与下载
    void checkUpdate() override;
    void checkUpdateReply(QNetworkReply *reply);
    void downloadFile(const QString &fileUrl, quint64 roundId) override;
    void downloadFileReply(QNetworkReply *reply, quint64 serial,
                           const QString &filePath, quint64 roundId);
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal, quint64 serial);
    void cancelDownload() override;

    // IP 归属（CDN 探测已随 HAS_CDN 一并移除）

private:
    // 网络线程入口守卫（委托 ProtocolClient 基类）。
    bool requireNetworkThread(const char *entry) const;

    // 下载目录（临时目录下的 yuny_update）。
    static QString downloadDirectory();
    // 从 URL 里取出文件名。
    static QString fileNameFromUrl(const QUrl &url);

    SessionData &m_session;
    // 当前微信通知轮次：回包打上发起时的请求号，避免旧回执串到新一轮。
    core::flow::RoundToken m_wxSend;
    core::flow::RoundToken m_wxStatus;
    // 按轮次句柄追踪当前活动 hop，进度/取消/终态都按轮次身份收敛，
    // 不再拿首跳 reply 指针当身份（重定向重放会换 reply）。
    net::http::RequestHandlePtr m_downloadHandle;
    core::flow::RoundToken m_downloadRound;
    // 落盘路径属于本轮唯一子目录，旧轮失配时绝不删新轮文件。
    QString m_downloadPath;
    // 车站目录下载单飞：坏缓存触发重下时不重复发请求。
    bool m_stationNameFetching = false;
    // 本模块专属线程池：只承载车站目录解析/写盘，析构时有界等待本模块任务，
    // 不再依赖全局 QThreadPool::waitForDone 被无关升级任务拖住。
    QThreadPool m_workPool;
};

#endif // NET_SUPPORTCLIENT_H
