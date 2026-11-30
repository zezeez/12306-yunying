#include "net/supportclient.h"
#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "12306.h"

#include <QNetworkReply>
#include <QStringList>
#include <QUrl>


#ifdef HAS_CDN
void SupportClient::getCdn()
{
    QUrl url(_(GETCDNURL));
    owner.http().anyGet(url, [this](QNetworkReply *reply_) { getCdnReply(reply_); });
    owner.logMessage(_("正在从服务器获取cdn..."));
}

void SupportClient::getCdnReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        owner.logMessage(_("获取cdn失败"));
        return;
    }
    int status = varMap[_("status")].toInt();
    if (status) {
        QString msg = varMap[_("msg")].toString();
        if (!msg.isEmpty()) {
            owner.logMessage(_("获取cdn失败，描述：%1").arg(msg));
            return;
        }
    }
    QStringList cdnList = varMap[_("cdnList")].toStringList();
    owner.logMessage(_("从服务器获取到%1个cdn").arg(cdnList.size()));
    if (!cdnList.isEmpty()) {
        owner.logMessage(_("正在进行cdn可用性测试..."));
        owner.cdn.clear();
        owner.cdn.addCdns(cdnList);
        owner.cdn.startTest();
    }

    //qDebug() << varMap;
}

void SupportClient::getIpLocation(const QString &ip)
{
    //QUrl url(_("http://ipapi.co/") + ip + _("/json"));
    QUrl url(_("http://api.db-ip.com/v2/free/") + ip);
    owner.http().anyGet(url, [this](QNetworkReply *reply_) { getIpLocationReply(reply_); });
}

void SupportClient::getIpLocationReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        return;
    }
    QString ip = varMap[_("ipAddress")].toString();
    QString city = varMap[_("city")].toString();
    QString region = varMap[_("stateProv")].toString();
    QString countryName = varMap[_("countryName")].toString();

    if (!ip.isEmpty() && !city.isEmpty()) {
        owner.events()->loginServerLocationChanged(ip, _("%1-%2-%3").arg(countryName, region, city));
    }
}
#else
// 接口要求这两个入口始终存在；未启用 CDN 的构建里它们是空实现。
void SupportClient::getCdn()
{
}

void SupportClient::getIpLocation(const QString &)
{
}
#endif
