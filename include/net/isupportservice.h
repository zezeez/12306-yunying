#ifndef NET_ISUPPORTSERVICE_H
#define NET_ISUPPORTSERVICE_H

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantMap>

// 支撑域的界面入口：检查更新、CDN 与 IP 归属、微信通知、文件下载。
//
// app 层只依赖这个接口：QNetworkReply、临时文件登记、车站名落盘等传输细节
// 仍留在实现（SupportClient）里。信号定义在接口上，实现类直接 emit 继承来的
// 信号，界面因此不必为了 connect 而 include `net/supportclient.h`。
class ISupportService : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~ISupportService() override = default;

    virtual void checkUpdate() = 0;
    virtual void getCdn() = 0;
    virtual void downloadFile(const QString &fileUrl) = 0;
    virtual void cancelDownload() = 0;
    virtual void sendWxNotify(const QString &sendKey, const QString &msg) = 0;
    virtual void queryWxNotifyStatus(const QString &pushId, const QString &readKey) = 0;
    virtual void getIpLocation(const QString &ip) = 0;

signals:
    void wxNotifyReplyReceived(const QVariantMap &data);
    void wxNotifyStatusReceived(const QVariantMap &data);
    void updateInfoReceived(const QVariantMap &data);
    void downloadProgressInitialized(qint64 receivedBytes, qint64 lastTime);
    void downloadFailed(const QUrl &url);
    void downloadFinished(const QUrl &url, const QByteArray &contents);
    void downloadProgressUpdated(qint64 bytesReceived, qint64 bytesTotal);
};

#endif // NET_ISUPPORTSERVICE_H
