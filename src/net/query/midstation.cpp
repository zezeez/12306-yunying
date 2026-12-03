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
#include <utility>

using net::http::HttpRequest;

MidTrainQuery::MidTrainQuery(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                             SessionData &session, net::QueryProtocolState &state,
                             PublishNotification publishNotification)
    : net::ProtocolClient(http, metrics, log)
    , m_session(session)
    , m_state(state)
    , m_publishNotification(std::move(publishNotification))
{
    m_timer.setInterval(5000);
    connect(&m_timer, &QTimer::timeout, this, &MidTrainQuery::queryTimeout);
}

MidTrainQuery::~MidTrainQuery() = default;

void MidTrainQuery::reset()
{
    m_pendingTrains.clear();
    m_currentTrain.clear();
    m_trainNoMap.clear();
    m_seatTypes.clear();
    m_passengerCount = 0;

    m_stations.clear();
    m_pendingStations.clear();
    m_midStation.clear();
    m_midName.clear();
    m_midPos = -1;
    m_currentTrainCode.clear();
    m_currentStation.first.clear();
    m_currentStation.second.clear();

    m_pause = false;
    m_complete = false;
}

void MidTrainQuery::start(const MidStationSelection &selection)
{
    // 一轮开始整体替换：没有「上一轮残留要不要清」的判断留给调用方。
    reset();
    m_trainNoMap = selection.trainNoMap;
    m_seatTypes = selection.seatTypes;
    m_passengerCount = selection.passengerCount;
    for (const QString &s : selection.trains) {
        QStringList train = s.split(' ');
        if (train.size() > 2) {
            train[1].remove(0, 1);
            m_pendingTrains.enqueue(train);
        }
    }
    m_timer.start();
}

void MidTrainQuery::stop()
{
    m_pause = true;
    m_timer.stop();
}

void MidTrainQuery::queryTimeout()
{
    if (m_complete) {
        m_timer.stop();
        return;
    }
    if (!m_pendingStations.isEmpty()) {
        queryStationTicket();
        return;
    }
    if (m_pendingTrains.isEmpty()) {
        m_complete = true;
        m_timer.stop();
        return;
    }
    m_currentTrain = m_pendingTrains.dequeue();
    queryTrain(m_currentTrain);
}

int MidTrainQuery::queryTrain(const QStringList &trainInfo)
{
    if (trainInfo.size() < 3) {
        return -1;
    }

    QStringList info = trainInfo;
    info[0] = m_trainNoMap.value(info[0]);
    // stationName to stationCode
    info[1] = m_session.getStaCode()->value(info[1]);
    info[2] = m_session.getStaCode()->value(info[2]);
    info.push_back(AppConfig::instance().snapshot()->getUserConfig().tourDate);

    const QString argsStr = _("?train_no=%1&from_station_telecode=%2&to_station_telecode=%3&depart_date=%4")
                                .arg(info[0], info[1], info[2], info[3]);
    QUrl url(_(QEURYTRAINSTOPSTATION) + argsStr);
    http().send(HttpRequest::get(url, EQUERYSTOPSTATIONANALYSIS), [this](QNetworkReply *reply_) { queryTrainStopStationReply(reply_); });
    return 0;
}

void MidTrainQuery::queryTrainStopStationReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }
    onStopStationReply(varMap);
}

int MidTrainQuery::onStopStationReply(const QVariantMap &data)
{
    if (m_currentTrain.size() < 3) {
        return -1;
    }
    QVariantMap data1 = data[_("data")].toMap();
    if (!data.isEmpty()) {
        QString trainCode;
        QVariantList data2 = data1[_("data")].toList();
        QVector<QString> stationVec;

        for (int i = 0; i < data2.length(); i++) {
            QVariantMap data3 = data2[i].toMap();
            QString s;
            if (i == 0) {
                trainCode = data3[_("station_train_code")].toString();
                stationVec.append(m_session.getStaCode()->value(m_currentTrain[1]));
            }
            s = data3["station_name"].toString();
            stationVec.append(m_session.getStaCode()->value(s));
        }
        initStations(trainCode, stationVec, m_currentTrain[2],
                     m_session.getStaCode()->value(m_currentTrain[2]));
    }
    return 0;
}

int MidTrainQuery::initStations(const QString &trainCode, const QVector<QString> &stations,
                                const QString &midName, const QString &midCode)
{
    if (!m_pendingStations.isEmpty() || stations.size() < 2) {
        return -1;
    }

    int i = 0;
    for (; i < stations.size(); i++) {
        if (stations[i] == midCode) {
            break;
        }
    }
    if (i >= stations.size()) {
        return -1;
    }

    m_midPos = i;
    m_currentTrainCode = trainCode;
    m_midName = midName;
    m_midStation = midCode;
    m_stations = stations;

    // 先查到达站之前的每一站，再查之后的每一站。
    for (int j = i; j > 0; j--) {
        m_pendingStations.enqueue(QPair<QString, QString>(stations[0], stations[j]));
    }
    for (int j = i + 1; j < stations.size(); j++) {
        m_pendingStations.enqueue(QPair<QString, QString>(stations[0], stations[j]));
    }
    return 0;
}

void MidTrainQuery::queryStationTicket()
{
    if (m_pause) {
        return;
    }
    const QPair<QString, QString> sta = m_pendingStations.dequeue();
    if (sta.first.isEmpty() || sta.second.isEmpty()) {
        return;
    }
    m_currentStation = sta;

    // 自己发车站票请求，_leftTicketUrl / frozenTrain 直接来自注入的共享状态，
    // 不再经过 owner 反向指针，也不需要把共享状态的所有权暴露给调用方。
    const UserConfig uc = AppConfig::instance().snapshot()->getUserConfig();
    const QString args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
                             .arg(uc.tourDate, sta.first, sta.second);
    QUrl url(m_state.leftTicketUrl + args);
    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    http().send(HttpRequest::query(url, headers), [this](QNetworkReply *reply_) { queryStationTicketReply(reply_); });
}

void MidTrainQuery::queryStationTicketReply(QNetworkReply *reply)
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
            m_state.leftTicketUrl = _(BASEURL PUBLICNAME) + '/' + queryUri.first(idx);
        }
        return;
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    data["requestUrl"] = reply->request().url();

    MidStationNotification notification;
    onStationTicketReply(data, notification);
    if (!notification.message.isEmpty() && m_publishNotification) {
        m_publishNotification(notification.title, notification.message,
                              notification.icon, notification.url);
    }
}

int MidTrainQuery::onStationTicketReply(const QVariantMap &data,
                                        MidStationNotification &notification)
{
    QVariantList resultList = data[_("result")].toList();
    QVector<QStringList> availableTrain;
    const core::StationCodeMap stationMap = core::stationCodeMapFromVariantMap(data[_("map")].toMap());

    if (resultList.isEmpty()) {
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
        selection.seatTypes = m_seatTypes;
        const AppConfig::ConfigSnapshot cfg = AppConfig::instance().snapshot();
        selection.grabSetting = cfg->grabSetting;
        selection.candidateSetting = cfg->candidateSetting;
        selection.isTrainFrozen = [this](const QString &trainLabel) {
            return m_state.frozenTrain.queryTrainIsFrozen(trainLabel);
        };
        Analysis ana(availableTrain, selection);
        QVector<std::pair<int, int>> seatVec;
        int trainNoIdx = ana.analysisOneTrain(seatVec, stationMap, m_currentTrainCode,
                                              m_seatTypes, m_passengerCount);
        if (trainNoIdx != -1) {
            m_complete = true;
            QString msg;
            msg = _("列车 <font color=\"#ff0000\">%1 %2-%3</font> 尚有")
                      .arg(availableTrain[trainNoIdx][ESTATIONTRAINCODE],
                           stationMap.value(availableTrain[trainNoIdx][EFROMSTATIONTELECODE]),
                           stationMap.value(availableTrain[trainNoIdx][ETOSTATIONTELECODE]));
            for (int i = 0; i < seatVec.size(); i++) {
                QString ticketStr = availableTrain[trainNoIdx][seatVec[i].first + EGGNUM];
                msg.append(_("%1余票<font color=\"#ff0000\">%2</font>，")
                               .arg(ticketIndexToSeatTypeName(seatVec[i].first),
                                    ticketStr == _("有") ? _("充足") : ticketStr + _("张")));
            }
            int pos = 0;
            for (int i = 0; i < m_stations.size(); i++) {
                if (m_stations[i] == m_currentStation.second) {
                    pos = i;
                    break;
                }
            }
            const int n = m_midPos - pos;
            if (n < 0) {
                msg.append(_("比到达站 %1 <font color=\"#ff0000\">多买 %2 站</font>，").arg(m_midName).arg(n));
            } else {
                msg.append(_("比到达站 %1 需<font color=\"#ff0000\">补票 %2 站</font>，").arg(m_midName).arg(n));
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
