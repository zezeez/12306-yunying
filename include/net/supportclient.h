#ifndef NET_SUPPORTCLIENT_H
#define NET_SUPPORTCLIENT_H

#include "net/isupportservice.h"
#include "net/protocolclient.h"
#include <QObject>
#include <QString>
#include <QPointer>
#include <QList>
#include <QtNetwork/QNetworkReply>
#include <QTemporaryFile>

class QNetworkReply;
class QByteArray;
class SessionData;

// 支撑域：检查更新、下载、IP 归属、微信通知、车站名文件。
// 只借用传输、事件与日志，不持有协议状态；临时文件登记表由组合根注入。
class SupportClient : public ISupportService, public net::ProtocolClient
{
    Q_OBJECT
public:
    SupportClient(HttpTransport &http, NetEvents &events, core::LogBus &log,
                  SessionData &session);

    // 车站名
    void getStationNameTxt();
    void getStationNameTxtReply(QNetworkReply *reply);
    void saveStationNameFile(const QString &fileName, const QByteArray &text);

    // 微信通知
    void sendWxNotify(const QString &sendKey, const QString &msg) override;
    void sendWxNotifyReply(QNetworkReply *reply);
    void queryWxNotifyStatus(const QString &pushId, const QString &readKey) override;
    void queryWxNotifyStatusReply(QNetworkReply *reply);

    // 检查更新与下载
    void checkUpdate() override;
    void checkUpdateReply(QNetworkReply *reply);
    void downloadFile(const QString &fileUrl) override;
    void downloadFileReply(QNetworkReply *reply);
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void cancelDownload() override;

    // IP 归属（CDN 探测已随 HAS_CDN 一并移除）

private:
    SessionData &m_session;
    QPointer<QNetworkReply> downloadReply;

};

#endif // NET_SUPPORTCLIENT_H
