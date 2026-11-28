#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "12306.h"

#include <QNetworkReply>
#include <QStringList>
#include <QUrl>


#ifdef HAS_CDN
void NetHelper::getCdn()
{
    QUrl url(_(GETCDNURL));
    anyGet(url, &NetHelper::getCdnReply);
    emit logMessage(_("正在从服务器获取cdn..."));
}

void NetHelper::getCdnReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        emit logMessage(_("获取cdn失败"));
        return;
    }
    int status = varMap[_("status")].toInt();
    if (status) {
        QString msg = varMap[_("msg")].toString();
        if (!msg.isEmpty()) {
            emit logMessage(_("获取cdn失败，描述：%1").arg(msg));
            return;
        }
    }
    QStringList cdnList = varMap[_("cdnList")].toStringList();
    emit logMessage(_("从服务器获取到%1个cdn").arg(cdnList.size()));
    if (!cdnList.isEmpty()) {
        emit logMessage(_("正在进行cdn可用性测试..."));
        cdn.clear();
        cdn.addCdns(cdnList);
        cdn.startTest();
    }

    //qDebug() << varMap;
}

void NetHelper::getIpLocation(const QString &ip)
{
    //QUrl url(_("http://ipapi.co/") + ip + _("/json"));
    QUrl url(_("http://api.db-ip.com/v2/free/") + ip);
    anyGet(url, &NetHelper::getIpLocationReply);
}

void NetHelper::getIpLocationReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        return;
    }
    QString ip = varMap[_("ipAddress")].toString();
    QString city = varMap[_("city")].toString();
    QString region = varMap[_("stateProv")].toString();
    QString countryName = varMap[_("countryName")].toString();

    if (!ip.isEmpty() && !city.isEmpty()) {
        emit loginServerLocationChanged(ip, _("%1-%2-%3").arg(countryName, region, city));
    }
}
#endif
