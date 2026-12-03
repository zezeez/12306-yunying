#include "net/query/midstation.h"
#include "net/transport/httptransport.h"
#include "net/query/queryprotocolstate.h"
#include "core/selection/analysis.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "core/protocol/traininfoparser.h"
#include "core/domain/literals.h"
#include "net/common/endpoints.h"
#include <QNetworkReply>
#include <QTime>
#include <QUrl>

MidStation::MidStation()
{

}

MidStation::~MidStation()
{

}

int MidStation::initStations(const QString &trainCode, const QVector<QString> &stations, const QString &mid)
{
    if (!pendingQueryStationQue.isEmpty()) {
        return -1;
    }
    if (stations.size() < 2) {
        return -1;
    }

    int i;
    for (i = 0; i < stations.size(); i++) {
        if ( stations[i] == mid) {
            break;
        }
    }

    if (i >= stations.size()) {
        return -1;
    }

    midPos = i;
    this->trainCode = trainCode;
    midStationVec = stations;
    midStation = mid;

    int j;

    for (j = i; j > 0; j--) {
        pendingQueryStationQue.enqueue(QPair<QString, QString>(stations[0], stations[j]));
    }

    for (j = i + 1; j < stations.size(); j++) {
        pendingQueryStationQue.enqueue(QPair<QString, QString>(stations[0], stations[j]));
    }

    return 0;
}

MidStationQuery::MidStationQuery(MidTrainQuery *host, HttpTransport &http,
                                 NetMetrics &metrics, core::LogBus &log,
                                 std::function<void(const QString &, const QString &,
                                                    const QString &, const QString &)> publishNotification)
    : net::ProtocolClient(http, metrics, log)
    , owner(host)
    , m_publishNotification(std::move(publishNotification))
{
}

MidStationQuery::~MidStationQuery() = default;

int MidStationQuery::query()
{
    QPair<QString, QString> sta;

    if (pause || owner == nullptr) {
        return -1;
    }
    sta = midStation.nextStation();
    if (sta.first.isEmpty() || sta.second.isEmpty()) {
        return 0;
    }
    currentStation = sta;

    // 自己发车站票请求：不再借查票域的接口，也就不存在「查票回包再回调中间站」的环。
    const UserConfig uc = AppConfig::instance().snapshot()->getUserConfig();
    const QString args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
                             .arg(uc.tourDate, sta.first, sta.second);
    QUrl url(owner->protocolState().leftTicketUrl + args);
    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    MidStationQuery *self = this;
    http().get2(url, [self](QNetworkReply *reply_) { self->queryStationTicketReply(reply_); }, headers);
    return 0;
}

void MidStationQuery::queryStationTicketReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }

    if (!varMap[QStringLiteral("status")].toBool()) {
        const QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            logMessage(_("查询失败，原因: %1").arg(messages[0]));
        }
        // 服务端会通过 c_url 给出下一次该用的余票接口地址，跟着更新。
        const QString queryUri = varMap[_("c_url")].toString();
        const int idx = queryUri.indexOf('?');
        if (idx != -1) {
            owner->protocolState().leftTicketUrl = _(BASEURL PUBLICNAME) + '/' + queryUri.first(idx);
        }
        return;
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    data["requestUrl"] = reply->request().url();

    MidStationNotification notification;
    queryReply(data, notification);
    if (!notification.message.isEmpty()) {
        if (m_publishNotification) {
            m_publishNotification(notification.title, notification.message,
                                  notification.icon, notification.url);
        }
    }
}

int MidStationQuery::queryReply(const QVariantMap &data, MidStationNotification &notification)
{
    QVariantList resultList = data[_("result")].toList();
    int resultListSize = resultList.size();
    QVector<QStringList> availableTrain;
    const core::StationCodeMap stationMap = core::stationCodeMapFromVariantMap(data[_("map")].toMap());

    if (resultListSize == 0) {
        return -1;
    }

    TrainInfoParseOptions parseOptions;
    parseOptions.minimumFields = ETRAININFOMAX;
    parseOptions.requireSecret = true;
    parseOptions.requireTrainCode = true;
    parseOptions.requireBookable = true;
    availableTrain = TrainInfoParser::parseList(resultList, parseOptions);

    if (!availableTrain.isEmpty()) {
        core::SelectionContext selection;
        selection.seatTypes = selectedSeatTypes;
        const AppConfig::ConfigSnapshot cfg = AppConfig::instance().snapshot();
        selection.grabSetting = cfg->grabSetting;
        selection.candidateSetting = cfg->candidateSetting;
        selection.isTrainFrozen = [this](const QString &trainLabel) {
            return owner->protocolState().frozenTrain.queryTrainIsFrozen(trainLabel);
        };
        Analysis ana(availableTrain, selection);
        QVector<std::pair<int, int>> seatVec;
        int trainNoIdx = ana.analysisOneTrain(seatVec, stationMap, currentTrainCode,
                                              selectedSeatTypes, passengerCount);
        if (trainNoIdx != -1) {
            complete = true;
            QString msg;
            int i;
            int pos, n;

            msg = _("列车 <font color=\"#ff0000\">%1 %2-%3</font> 尚有").arg(availableTrain[trainNoIdx][ESTATIONTRAINCODE],
                                              stationMap.value(availableTrain[trainNoIdx][EFROMSTATIONTELECODE]),
                                              stationMap.value(availableTrain[trainNoIdx][ETOSTATIONTELECODE]));
            for (i = 0; i < seatVec.size(); i++) {
                QString ticketStr = availableTrain[trainNoIdx][seatVec[i].first + EGGNUM];
                msg.append(_("%1余票<font color=\"#ff0000\">%2</font>，").arg(ticketIndexToSeatTypeName(seatVec[i].first),
                                                ticketStr == _("有") ? _("充足") : ticketStr + _("张")));
            }
            const QVector<QString> &stations = midStation.stationsCode();
            int midPos = midStation.midCodePos();
            pos = 0;
            for (i = 0; i < stations.size(); i++) {
                if (stations[i] == currentStation.second) {
                    pos = i;
                    break;
                }
            }
            n = midPos - pos;
            if (n < 0) {
                msg.append(_("比到达站 %1 <font color=\"#ff0000\">多买 %2 站</font>，").arg(midName).arg(n));
            } else {
                msg.append(_("比到达站 %1 需<font color=\"#ff0000\">补票 %2 站</font>，").arg(midName).arg(n));
            }
            msg.append(_("余票信息实时变化，请以查询为准"));
            notification.title = QTime::currentTime().toString("hh:mm:ss");
            notification.message = msg;
            notification.icon = "://img/train_icon.png";
            notification.url = data.value("requestUrl").toString();
        }
    }

    return 0;
}

MidTrainQuery::MidTrainQuery(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                             SessionData &session, net::QueryProtocolState &state,
                             std::function<void(const QString &, const QString &,
                                                const QString &, const QString &)> publishNotification)
    : net::ProtocolClient(http, metrics, log)
    , m_session(session)
    , m_state(state)
    , midStationQuery(this, http, metrics, log, std::move(publishNotification))
{
    t.setInterval(5000);
    connect(&t, &QTimer::timeout, this, &MidTrainQuery::queryTimeout);
}

MidTrainQuery::~MidTrainQuery()
{

}

int MidTrainQuery::initTrain(const QList<QString> &selectedTrains,
                             const QMap<QString, QString> &selectedTrainNoMap,
                             const QList<QString> &selectedSeatTypes, int passengerCount)
{
    if (!pendingTrain.isEmpty()) {
        return -1;
    }
    trainNoMap = selectedTrainNoMap;
    this->selectedSeatTypes = selectedSeatTypes;
    this->passengerCount = passengerCount;
    QStringList train;

    for (const QString &s : selectedTrains) {
        train = s.split(' ');
        if (train.size() > 2) {
            train[1].remove(0, 1);
            pendingTrain.enqueue(train);
        }
    }

    return 0;
}

int MidTrainQuery::query(QStringList trainInfo)
{
    if (trainInfo.size() < 3) {
        return -1;
    }

    trainInfo[0] = trainNoMap.value(trainInfo[0]);
    // stationName to stationCode
    trainInfo[1] = m_session.getStaCode()->value(trainInfo[1]);
    trainInfo[2] = m_session.getStaCode()->value(trainInfo[2]);
    trainInfo.push_back(AppConfig::instance().snapshot()->getUserConfig().tourDate);

    const QString argsStr = _("?train_no=%1&from_station_telecode=%2&to_station_telecode=%3&depart_date=%4")
                                .arg(trainInfo[0], trainInfo[1], trainInfo[2], trainInfo[3]);
    QUrl url(_(QEURYTRAINSTOPSTATION) + argsStr);
    http().get(url, [this](QNetworkReply *reply_) { queryTrainStopStationReply(reply_); },
              EQUERYSTOPSTATIONANALYSIS);
    return 0;
}

void MidTrainQuery::queryTrainStopStationReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }
    queryReply(varMap);
}

int MidTrainQuery::queryReply(const QVariantMap &data)
{
    if (currentTrain.size() < 3) {
        return -1;
    }
    QVariantMap data1 = data[_("data")].toMap();
    if (!data.isEmpty()) {
        QString trainCode;
        QVariantList data2 = data1[_("data")].toList();
        QVector<QString> stationVec;
        SessionData *sessionData = &m_session;

        for (int i = 0; i < data2.length(); i++) {
            QVariantMap data3 = data2[i].toMap();
            QString s;
            if (i == 0) {
                trainCode = data3[_("station_train_code")].toString();
                stationVec.append(sessionData->getStaCode()->value(currentTrain[1]));
            }
            s = data3["station_name"].toString();
            stationVec.append(sessionData->getStaCode()->value(s));
        }
        // MidStationQuery::initStations 需要 6 个参数，这里走 MidTrainQuery 自己的 4 参封装，
        // 由封装把 initTrain 时缓存的 selectedSeatTypes/passengerCount 一起传下去。
        initStations(trainCode, stationVec, currentTrain[2],
                     m_session.getStaCode()->value(currentTrain[2]));
    }

    return 0;
}
