#ifndef UPGRADEMANAGER_H
#define UPGRADEMANAGER_H
#include <QProgressDialog>
#include <QStringList>

#include "app/services/iupgradecontroller.h"

struct FileSizeFmt {
    int main;
    int decimal;
    QString sizeUnit;
};

namespace net { class NetworkExecutor; }
class ISupportService;

class UpgradeManager : public QObject, public IUpgradeController
{
    Q_OBJECT
public:
    explicit UpgradeManager(net::NetworkExecutor *executor, ISupportService *support, QObject *parent = nullptr);
    ~UpgradeManager() override;
    // 升级包的下载进度/失败/完成事件由升级管理器自己订阅。
    void wireServiceEvents() override;
    QString fileNameFromUrl(const QString &url);
    struct FileSizeFmt fileSizeToHumanNice(qint64 size);
    void setNewVersion(const QString &newVer) override;
    void setUpgradeUrl(const QString &url) override;
    // 服务端返回的包 SHA-256（十六进制）。有值时必须匹配，否则拒绝安装。
    void setExpectedSha256(const QString &hash) override;
    // 清单能不能用：下载地址在允许名单内、传输受控、摘要存在且格式合法。
    bool manifestAcceptable(const QString &downloadUrl, const QString &sha256) const override;
    void prepareUpgrade() override;
    void cancelUpgrade();
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void downloadFailed(const QUrl &url);
    void downloadFinished(const QUrl &url, const QByteArray &fileContent);
    int startProcess(const QString &file);
    void doUpgrade(const QString &fileName);
    void upgradeFinished();
    void downloadProgressInit(qint64 receivedBytes, qint64 lastTime);

private:
    // 更新包只允许来自名单里的主机，且必须带可校验的摘要。
    // 判定规则在 core::update::checkUpdateManifest（纯逻辑，可单测），
    // 这里只负责把名单与措辞接上。
    QStringList allowedDownloadHosts() const;
    QStringList insecureDownloadHosts() const;
    void copyDirRecursively(const QString &from, const QString &to);

    net::NetworkExecutor *m_executor = nullptr;

    ISupportService *m_support = nullptr;
    QProgressDialog *updatePd = nullptr;
    QString downloadFileName;
    QString newVersion;
    QString upgradeUrl;
    QString expectedSha256;
    qint64 lastDownloadTime;
    qint64 lastBytesReceived;
    struct FileSizeFmt lastSizeInSec;
};

#endif // UPGRADEMANAGER_H
