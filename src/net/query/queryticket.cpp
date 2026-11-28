#include "net/query/queryticket.h"
#include "core/domain/literals.h"
#include "12306.h"
#include <QFile>
#include <QUrl>


QueryTicket::QueryTicket(NetHelper &owner, SessionData &sessionData, ConfigData &configData)
    : owner(owner),
      sessionData(sessionData),
      configData(configData)
{
}

void QueryTicket::leftTicketInit()
{
    QUrl url(_(LEFTTICKETINIT));
    owner.get2(url, &NetHelper::leftTicketInitReply);
}

void QueryTicket::leftTicketInitReply(QNetworkReply *reply)
{
    QString &station_version = sessionData.stationVersion;
    QVariantMap varMap;
    QString k(_("station_name.js?station_version="));
    QString r;
    int pos, pos2;

    owner.replyIsOk(reply, varMap);
    r = varMap[_("data")].toString();
    if (!r.isEmpty()) {
        pos = r.indexOf(k);
        if (pos != -1) {
            pos2 = r.indexOf('"', pos + k.length());
            if (pos2 != -1) {
               station_version = r.sliced(pos + k.length(), pos2 - (pos + k.length()));
            }
        }
    }

    QFile f(sessionData.stationNameFilePath());
    if (!f.exists()) {
        owner.getStationNameTxt();
    } else {
        if (f.open(QFile::ReadOnly)) {
            emit owner.stationNamesReceived(f.readAll());
            f.close();
        }
    }
}

void QueryTicket::queryTicket()
{
    QUrl url;
    UserConfig &uc = configData.getUserConfig();
    QString args;

    args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
               .arg(uc.tourDate, uc.staFromCode, uc.staToCode);
    url.setUrl(owner.queryLeftTicketUrl + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    owner.get2(url, &NetHelper::queryTicketReply, headers);
}

void QueryTicket::queryTicketReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        return;
    }
    //qDebug() << varMap;

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            emit owner.logMessage(_("查询失败，原因: %1").arg(messages[0]));
        }
        QString queryUri = varMap[_("c_url")].toString();
        int idx = queryUri.indexOf('?');
        if (idx != -1) {
            QString s = queryUri.first(idx);
            owner.queryLeftTicketUrl = _(BASEURL PUBLICNAME) + '/' + s;
        }
        return;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    emit owner.ticketDataReceived(data);
}

void QueryTicket::queryStationTicket(const QString &staFromCode, const QString &staToCode)
{
    QUrl url;
    UserConfig &uc = configData.getUserConfig();
    QString args;

    if (staFromCode == staToCode) {
        return;
    }
    args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
               .arg(uc.tourDate, staFromCode, staToCode);
    url.setUrl(owner.queryLeftTicketUrl + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    owner.get2(url, &NetHelper::queryStationTicketReply, headers);
}

void QueryTicket::queryStationTicketReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0) {
        return;
    }

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            emit owner.logMessage(_("查询失败，原因: %1").arg(messages[0]));
        }
        QString queryUri = varMap[_("c_url")].toString();
        int idx = queryUri.indexOf('?');
        if (idx != -1) {
            QString s = queryUri.first(idx);
            owner.queryLeftTicketUrl = _(BASEURL PUBLICNAME) + '/' + s;
        }
        return;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    data["requestUrl"] = reply->request().url();
    MidStationNotification notification;
    owner.midTrain.queryMidStationReply(data, notification);
    if (!notification.message.isEmpty()) {
        emit owner.midStationNotificationRequested(notification.title, notification.message,
                                                   notification.icon, notification.url);
    }
}

void QueryTicket::queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType)
{
    QUrl url;
    QString argsStr;

    if (args.size() < 4)
        return;
    argsStr = _("?train_no=%1&from_station_telecode=%2&to_station_telecode=%3&depart_date=%4")
               .arg(args[0], args[1], args[2], args[3]);
    url.setUrl(_(QEURYTRAINSTOPSTATION) + argsStr);
    owner.get(url, &NetHelper::queryTrainStopStationReply, queryType);
}

void QueryTicket::queryTrainStopStationReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;

    enum QUERYTYPE queryType = static_cast<enum QUERYTYPE>(reply->request().attribute(QNetworkRequest::User).toInt());
    if (queryType == EQUERYSTOPSTATIONANALYSIS) {
        owner.midTrain.queryReply(varMap);
    } else {
        emit owner.stopStationDataReceived(varMap);
    }
}

void NetHelper::leftTicketInit()
{
    queryTicketImpl->leftTicketInit();
}

void NetHelper::leftTicketInitReply(QNetworkReply *reply)
{
    queryTicketImpl->leftTicketInitReply(reply);
}

void NetHelper::queryTicket()
{
    queryTicketImpl->queryTicket();
}

void NetHelper::queryTicketReply(QNetworkReply *reply)
{
    queryTicketImpl->queryTicketReply(reply);
}

void NetHelper::queryStationTicket(const QString &staFromCode, const QString &staToCode)
{
    queryTicketImpl->queryStationTicket(staFromCode, staToCode);
}

void NetHelper::queryStationTicketReply(QNetworkReply *reply)
{
    queryTicketImpl->queryStationTicketReply(reply);
}

void NetHelper::queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType)
{
    queryTicketImpl->queryTrainStopStation(args, queryType);
}

void NetHelper::queryTrainStopStationReply(QNetworkReply *reply)
{
    queryTicketImpl->queryTrainStopStationReply(reply);
}
