#include "net/query/midstation.h"
#include "net/transport/httptransport.h"
#include "net/query/queryprotocolstate.h"
#include "core/selection/analysis.h"
#include "core/session/sessiondata.h"
#include "core/protocol/traininfoparser.h"
#include "core/domain/literals.h"
#include "core/domain/passenger_type.h"
#include "core/domain/query_date.h"
#include "net/common/endpoints.h"
#include <QNetworkReply>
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

bool MidTrainQuery::requireNetworkThread(const char *entry) const
{
    // 统一委托 ProtocolClient 基类守卫（debug 断言 + release 拒绝/日志），
    // 与 QueryTicket/PayClient/LoginClient/SupportClient 同一口径。
    // this 是 MidTrainQuery 自身的 QObject，thread() 即其所属线程。
    return ProtocolClient::requireNetworkThread(this, entry, "MidTrainQuery");
}

void MidTrainQuery::reset()
{
    // P1-7：递增代次使上一轮所有在途回包失效；重置单飞标志。
    ++m_generation;
    m_trainInFlight = false;
    m_stationInFlight = false;
    m_pendingTrains.clear();
    m_currentTrain = core::TrainIdentifyKey();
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
    // 本类直接拥有 QTimer，不经 NetworkStack 入口转调，必须在自身边界拒绝
    // 跨线程调用；release 下 Q_ASSERT 被裁掉，靠这里的运行时判定兜底。
    if (!requireNetworkThread("start")) {
        return;
    }
    // 一轮开始整体替换：没有「上一轮残留要不要清」的判断留给调用方。
    reset();
    m_trainNoMap = selection.trainNoMap;
    m_seatTypes = selection.seatTypes;
    m_passengerCount = selection.passengerCount;
    // 车次身份是结构化的：直接排队即可，不需要再把展示文本切开还原。
    for (const core::TrainIdentifyKey &key : selection.trains) {
        if (!key.isEmpty()) {
            m_pendingTrains.enqueue(key);
        }
    }
    m_timer.start();
}

void MidTrainQuery::stop()
{
    if (!requireNetworkThread("stop")) {
        return;
    }
    // P1-7：stop 也递增代次，旧回包即使到达也会被按 generation 校验丢弃。
    ++m_generation;
    m_trainInFlight = false;
    m_stationInFlight = false;
    m_pause = true;
    m_timer.stop();
}

void MidTrainQuery::queryTimeout()
{
    if (m_complete) {
        m_timer.stop();
        return;
    }
    // P1-7：每类请求单飞——上一拍未回包则跳过本拍。5s 定时 + 允许重放的
    // 传输层下，单请求落在 5–10s 是合法的，重复发会让回包按新状态错配。
    if (!m_pendingStations.isEmpty()) {
        if (!m_stationInFlight) {
            queryStationTicket();
        }
        return;
    }
    // C3：最后一个待查站出队后 m_pendingStations 为空，但站余票回包仍可能在途；
    // 此时不得推进下一车次，否则站表回包覆写共享成员、旧余票按新车次解释。
    if (m_stationInFlight) {
        return;
    }
    if (m_trainInFlight) {
        return; // 车次站表请求仍在途，等下一拍
    }
    if (m_pendingTrains.isEmpty()) {
        m_complete = true;
        m_timer.stop();
        return;
    }
    m_currentTrain = m_pendingTrains.dequeue();
    queryTrain(m_currentTrain);
}

int MidTrainQuery::queryTrain(const core::TrainIdentifyKey &trainKey)
{
    if (trainKey.isEmpty()) {
        return -1;
    }

    // 车次号 → 12306 内部编号；站名 → 站码。
    const QString trainNo = m_trainNoMap.value(trainKey.trainCode());
    const QString fromCode = m_session.getStaCode()->value(trainKey.fromStationName());
    const QString toCode = m_session.getStaCode()->value(trainKey.toStationName());
    const QString date = configSnapshot()->getUserConfig().tourDate;

    const QString argsStr = _("?train_no=%1&from_station_telecode=%2&to_station_telecode=%3&depart_date=%4")
                                .arg(trainNo, fromCode, toCode, date);
    QUrl url(_(QEURYTRAINSTOPSTATION) + argsStr);
    // P1-7：按值捕获请求身份与代次；回调只解释自己那一拍的 trainKey，
    // 迟到回包在回调开头按 generation 校验丢弃，不再读共享 m_currentTrain。
    m_trainInFlight = true;
    const quint64 generation = m_generation;
    http().send(HttpRequest::get(url, EQUERYSTOPSTATIONANALYSIS),
                [this, trainKey, generation](QNetworkReply *reply_) {
                    queryTrainStopStationReply(reply_, trainKey, generation);
                });
    return 0;
}

void MidTrainQuery::queryTrainStopStationReply(QNetworkReply *reply,
                                               core::TrainIdentifyKey trainKey,
                                               quint64 generation)
{
    // P1-7：代次不符 = stop/reset 后的迟到回包，整条丢弃。
    if (generation != m_generation) {
        return;
    }
    m_trainInFlight = false;
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        return;
    }
    onStopStationReply(varMap, trainKey);
}

int MidTrainQuery::onStopStationReply(const QVariantMap &data,
                                      const core::TrainIdentifyKey &trainKey)
{
    // P1-7：用请求时按值捕获的 trainKey 解释站表，不读共享 m_currentTrain。
    if (trainKey.isEmpty()) {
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
                stationVec.append(m_session.getStaCode()->value(trainKey.fromStationName()));
            }
            s = data3["station_name"].toString();
            stationVec.append(m_session.getStaCode()->value(s));
        }
        initStations(trainCode, stationVec, trainKey.toStationName(),
                     m_session.getStaCode()->value(trainKey.toStationName()));
    }
    return 0;
}

int MidTrainQuery::initStations(const QString &trainCode, const QVector<QString> &stations,
                                const QString &midName, const QString &midCode)
{
    if (!m_pendingStations.isEmpty() || m_stationInFlight || stations.size() < 2) {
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
    const auto cfg = configSnapshot();
    const UserConfig uc = cfg->getUserConfig();
    const bool studentTicket =
        core::studentTicketEnabled(cfg->grabSetting.isStudent, uc.tourDate);
    const QString args = _("?leftTicketDTO.train_date=%1&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=%4")
                             .arg(uc.tourDate, sta.first, sta.second,
                                  core::queryPurposeCodes(studentTicket));
    QUrl url(m_state.leftTicketUrl() + args);
    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    // P1-7：按值捕获本拍车站与代次；迟到回包按 generation 丢弃。
    m_stationInFlight = true;
    const quint64 generation = m_generation;
    http().send(HttpRequest::query(url, headers,
                                   net::http::queryCookieScope(uc.anonymousQuery)),
                [this, sta, generation](QNetworkReply *reply_) {
                    queryStationTicketReply(reply_, sta, generation);
                });
}

void MidTrainQuery::queryStationTicketReply(QNetworkReply *reply,
                                            QPair<QString, QString> station,
                                            quint64 generation)
{
    // P1-7：代次不符 = 迟到回包，丢弃。
    if (generation != m_generation) {
        return;
    }
    m_stationInFlight = false;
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
        const int idx = static_cast<int>(queryUri.indexOf('?'));
        if (idx != -1) {
            m_state.setLeftTicketUrl(_(BASEURL PUBLICNAME) + '/' + queryUri.first(idx));
        }
        return;
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    data["requestUrl"] = reply->request().url();

    net::MidStationNotice notice;
    onStationTicketReply(data, notice, station);
    if (!notice.trainCode.isEmpty() && m_publishNotification) {
        // B10：只把事实值和原始链接交给 app；标题/图标/HTML 文案不在这里生成。
        m_publishNotification(notice, QUrl::fromUserInput(data.value(QStringLiteral("requestUrl")).toString()));
    }
}

int MidTrainQuery::onStationTicketReply(const QVariantMap &data,
                                        net::MidStationNotice &notice,
                                        const QPair<QString, QString> &station)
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
        const net::ProtocolClient::ConfigSnapshot cfg = configSnapshot();
        selection.grabSetting = cfg->grabSetting;
        selection.candidateSetting = cfg->candidateSetting;
        // 冻结车次按值快照传入，分析期间不再读网络线程的活表。
        selection.frozenTrains = m_state.frozenTrain().snapshot();
        // 分析层只产出事实；通知的标题/正文/图标由 app 层拼装。
        core::analysis::SelectionSnapshot snapshot;
        snapshot.trains = core::trainRowsFromLists(availableTrain);
        snapshot.context = selection;
        snapshot.stationMap = stationMap;
        const core::analysis::AnalysisResult analysisResult = core::analysis::analyzeSingleTrain(
            snapshot, m_currentTrainCode, m_seatTypes, m_passengerCount);
        if (analysisResult.hasSelectedTrain()) {
            m_complete = true;
            // 不能在这里重新声明 notice：B10 之后它由调用方传入，重新声明会把
            // 解析出的事实写进局部变量，外层永远发不出 midStationNotificationReady。
            notice.trainCode = availableTrain[analysisResult.train.index][ESTATIONTRAINCODE];
            notice.fromStation =
                stationMap.value(availableTrain[analysisResult.train.index][EFROMSTATIONTELECODE]);
            notice.toStation =
                stationMap.value(availableTrain[analysisResult.train.index][ETOSTATIONTELECODE]);
            for (const core::analysis::SeatPick &pick : analysisResult.seatPicks) {
                notice.seats.append(qMakePair(pick.name, pick.ticketCount));
            }
            int pos = 0;
            for (int i = 0; i < m_stations.size(); i++) {
                if (m_stations[i] == station.second) {
                    pos = i;
                    break;
                }
            }
            notice.midStation = m_midName;
            notice.extraStations = m_midPos - pos;
        }
    }
    return 0;
}
