#ifndef NET_SUPPORTCLIENT_H
#define NET_SUPPORTCLIENT_H

#include <QObject>
#include <QString>
#include <QPointer>
#include <QList>
#include <QtNetwork/QNetworkReply>
#include <QTemporaryFile>

class QNetworkReply;
class QByteArray;
class NetHelper;

// 支撑域：检查更新、下载、CDN 与 IP 归属、微信通知、车站名文件。
// 只通过 NetHelper &owner 借用传输与信号，不持有协议状态。
class SupportClient : public QObject
{
    Q_OBJECT
public:
    explicit SupportClient(NetHelper &owner);
    ~SupportClient();

    // 支付页等临时文件登记，统一在析构时清理
    void addTempFile(QTemporaryFile *file, int timeoutMs);

    // 车站名
    void getStationNameTxt();
    void getStationNameTxtReply(QNetworkReply *reply);
    void saveStationNameFile(const QString &fileName, const QByteArray &text);

    // 微信通知
    void sendWxNotify(const QString &sendKey, const QString &msg);
    void sendWxNotifyReply(QNetworkReply *reply);
    void queryWxNotifyStatus(const QString &pushId, const QString &readKey);
    void queryWxNotifyStatusReply(QNetworkReply *reply);

    // 检查更新与下载
    void checkUpdate();
    void checkUpdateReply(QNetworkReply *reply);
    void downloadFile(const QString &fileUrl);
    void downloadFileReply(QNetworkReply *reply);
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void cancelDownload();

    // CDN 与 IP 归属
    void getCdn();
    void getCdnReply(QNetworkReply *reply);
    void getIpLocation(const QString &ip);
    void getIpLocationReply(QNetworkReply *reply);

private:
    NetHelper &owner;
    QPointer<QNetworkReply> downloadReply;
    QList<std::pair<QTemporaryFile *, int>> tempFilesList;

signals:
    void wxNotifyReplyReceived(const QVariantMap &data);
    void wxNotifyStatusReceived(const QVariantMap &data);
    void updateInfoReceived(const QVariantMap &data);
    void downloadProgressInitialized(qint64 receivedBytes, qint64 lastTime);
    void downloadFailed(const QUrl &url);
    void downloadFinished(const QUrl &url, const QByteArray &contents);
    void downloadProgressUpdated(qint64 bytesReceived, qint64 bytesTotal);
};

#endif // NET_SUPPORTCLIENT_H
