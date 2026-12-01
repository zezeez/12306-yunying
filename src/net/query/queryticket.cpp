#include "net/query/queryticket.h"
#include "net/orderflow/orderflowimpl.h"
#include "net/supportclient.h"
#include "core/domain/literals.h"
#include "12306.h"
#include <QFile>
#include <QUrl>
#include "net/httptransport.h"
#include "net/midstation.h"


QueryTicket::QueryTicket(NetHelper &owner, SessionData &sessionData)
    : IQueryService(&owner),
      owner(owner),
      sessionData(sessionData)
{
    // 排队连接需要这个类型：注册放在构造函数里，任何入口（含测试工具）
    // 只要创建了 QueryTicket 就不会静默丢信号。
    qRegisterMetaType<QVector<PassengerInfo>>("QVector<PassengerInfo>");
    qRegisterMetaType<core::TicketQueryResult>("core::TicketQueryResult");
}

AppConfig::ConfigSnapshot QueryTicket::config() const
{
    return AppConfig::instance().snapshot();
}

void QueryTicket::leftTicketInit()
{
    QUrl url(_(LEFTTICKETINIT));
    owner.http().get2(url, [this](QNetworkReply *reply_) { leftTicketInitReply(reply_); });
}

void QueryTicket::leftTicketInitReply(QNetworkReply *reply)
{
    QString &station_version = sessionData.stationVersion;
    QVariantMap varMap;
    QString k(_("station_name.js?station_version="));
    QString r;
    int pos, pos2;

    owner.http().replyIsOk(reply, varMap);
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
        owner.supportClient->getStationNameTxt();
    } else {
        if (f.open(QFile::ReadOnly)) {
            emit owner.events()->stationNamesReceived(f.readAll());
            f.close();
        }
    }
}

void QueryTicket::queryTicket()
{
    // 单飞：轮询间隔可能短于一次慢请求，叠加的请求会让旧结果覆盖新结果，
    // 也容易被 12306 限流。上一轮没回来就跳过这一拍。
    if (m_ticketQueryInFlight) {
        return;
    }
    m_ticketQueryInFlight = true;

    QUrl url;
    // 拷贝一份：快照对象在离开作用域后就没人持有了，配置值要随请求一起存活。
    const UserConfig uc = config()->getUserConfig();
    QString args;

    args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
               .arg(uc.tourDate, uc.staFromCode, uc.staToCode);
    url.setUrl(owner.queryLeftTicketUrl + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    owner.http().get2(url, [this](QNetworkReply *reply_) { queryTicketReply(reply_); }, headers);
}

void QueryTicket::queryTicketReply(QNetworkReply *reply)
{
    // 无论成功失败都要放开单飞标记，否则一次网络错误会让轮询永久停摆。
    m_ticketQueryInFlight = false;

    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        return;
    }
    //qDebug() << varMap;

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            owner.logMessage(_("查询失败，原因: %1").arg(messages[0]));
        }
        QString queryUri = varMap[_("c_url")].toString();
        int idx = queryUri.indexOf('?');
        if (idx != -1) {
            QString s = queryUri.first(idx);
            owner.queryLeftTicketUrl = _(BASEURL PUBLICNAME) + '/' + s;
        }
        return;
    }
    const QVariantMap data = varMap[QStringLiteral("data")].toMap();
    emit emit ticketQueryResultReceived(core::TicketQueryResult::parse(data));
}

void QueryTicket::queryStationTicket(const QString &staFromCode, const QString &staToCode)
{
    QUrl url;
    // 拷贝一份：快照对象在离开作用域后就没人持有了，配置值要随请求一起存活。
    const UserConfig uc = config()->getUserConfig();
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
    owner.http().get2(url, [this](QNetworkReply *reply_) { queryStationTicketReply(reply_); }, headers);
}

void QueryTicket::queryStationTicketReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        return;
    }

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            owner.logMessage(_("查询失败，原因: %1").arg(messages[0]));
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
    owner.midStationQuery().queryMidStationReply(data, notification);
    if (!notification.message.isEmpty()) {
        emit owner.events()->midStationNotificationRequested(notification.title, notification.message,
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
    owner.http().get(url, [this](QNetworkReply *reply_) { queryTrainStopStationReply(reply_); }, queryType);
}

void QueryTicket::queryTrainStopStationReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;

    enum QUERYTYPE queryType = static_cast<enum QUERYTYPE>(reply->request().attribute(QNetworkRequest::User).toInt());
    if (queryType == EQUERYSTOPSTATIONANALYSIS) {
        owner.midStationQuery().queryReply(varMap);
    } else {
        emit emit stopStationDataReceived(varMap);
    }
}

// ---- 以下从 NetHelper 迁入：乘车人、起售、临客时刻、冻结车次 ----
void QueryTicket::getPassengerInfo()
{
    QUrl url(QStringLiteral(GETPASSENGERINFODTOS));
    ReqParam param;
    param.put(_("_json_att"), _(""));
    // 与网页一致：拿到下单 token 后，取乘车人要带它；未下单前网页不带这个字段。
    if (!sessionData.submitTicketInfo.repeatSubmitToken.isEmpty()) {
        param.put(_("REPEAT_SUBMIT_TOKEN"), sessionData.submitTicketInfo.repeatSubmitToken);
    }

    owner.http().post(url, param, [this](QNetworkReply *reply_) { getPassengerInfoReply(reply_); });
}

void QueryTicket::getPassengerInfoReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        owner.logMessage(_("获取乘车人失败，status为false"));
        return;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        owner.logMessage(_("获取乘车人失败，数据为空"));
        return;
    }
    bool isExist = data[QStringLiteral("isExist")].toBool();
    if (!isExist) {
        QString exMsg = data[_("exMsg")].toString();
        if (!exMsg.isEmpty()) {
            owner.logMessage(_("获取乘车人失败，原因：%1").arg(exMsg));
        }
        bool noLogin = data[_("noLogin")].toBool();
        if (noLogin) {
            emit passengerDialogHideRequested();
            owner.events()->loginExpired();
        }
        return;
    }
    QVariantList list = data[QStringLiteral("normal_passengers")].toList();
    if (list.isEmpty()) {
        owner.logMessage(_("乘车人列表为空"));
        return;
    }
    //qDebug() << list;

    const QStringList selectedPassengers = owner.orderFlowImpl->grabSelectionNames();
    sessionData.passenger.clear();
    QStringList selectedPassengerItems;
    QStringList unselectedPassengerItems;

    foreach (auto i, list) {
        QVariantMap map = i.toMap();
        PassengerInfo pinfo;

        pinfo = sessionData.setPassengerInfo(map);
        sessionData.passenger.push_back(pinfo);

        if (selectedPassengers.contains(pinfo.passName)) {
            selectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
        } else {
            unselectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
        }
    }
    sessionData.djPassenger.clear();
    list = data[_("dj_passengers")].toList();
    if (!list.isEmpty()) {
        foreach (auto i, list) {
            QVariantMap map = i.toMap();
            PassengerInfo pinfo;

            pinfo = sessionData.setPassengerInfo(map);
            sessionData.djPassenger.push_back(pinfo);
            if (selectedPassengers.contains(pinfo.passName)) {
                selectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
            } else {
                unselectedPassengerItems.append(pinfo.passName + '(' + pinfo.passTypeName + ')');
            }
        }
    }
    emit passengersSnapshotReady(sessionData.passenger);
    emit passengerListsUpdated(selectedPassengerItems, unselectedPassengerItems);
    QString message = data[QStringLiteral("notify_for_gat")].toString();
    if (!message.isEmpty()) {
        owner.events()->messageBoxRequested(InformationMessage, _("温馨提示"), message);
    }
}

bool QueryTicket::queryFrozenTrain(const QString &trainDesc)
{
    return owner.frozenTrain.queryTrainIsFrozen(trainDesc);
}

void QueryTicket::queryScName(const QString &staCode)
{
    QUrl url(_(QUERYSCNAME));
    ReqParam param;
    param.put(_("station_telecode"), staCode);
    owner.http().post(url, param, [this](QNetworkReply *reply_) { queryScNameReply(reply_); });
}

void QueryTicket::queryScNameReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        return;
    }
    emit saleTimeDataReceived(varMap);
}

void QueryTicket::queryAllCacheSaleTime()
{
    QUrl url(_(QUERYALLCACHESALETIME));
    ReqParam param;
    owner.http().post(url, param, [this](QNetworkReply *reply_) { queryAllCacheSaleTimeReply(reply_); });
}

void QueryTicket::queryAllCacheSaleTimeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        return;
    }
    emit allSaleTimeDataReceived(varMap);
}

void QueryTicket::queryLcTime(const QString &staCode, const QString &date)
{
    QUrl url(_(QUERYLCTIME));
    ReqParam param;
    param.put(_("from_station_telecode"), staCode);
    param.put(_("trainDate"), date);
    owner.http().post(url, param, [this](QNetworkReply *reply_) { queryLcTimeReply(reply_); });
}

void QueryTicket::queryLcTimeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (owner.http().replyIsOk(reply, varMap) < 0) {
        return;
    }
    emit lcTimeDataReceived(varMap);
}

void QueryTicket::installStationDirectory(const StationDirectory &dir)
{
    for (const StationEntry &entry : dir.entries) {
        sessionData.setStationCode(entry.name, entry.code);
    }
}

QString QueryTicket::stationCode(const QString &stationName) const
{
    return sessionData.staCode.value(stationName);
}

const QVector<PassengerInfo> &QueryTicket::passengers() const
{
    return sessionData.passenger;
}
