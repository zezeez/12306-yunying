#include "net/midstation.h"
#include "net/nethelper.h"
#include "net/query/queryticket.h"
#include "core/analysis/analysis.h"
#include "core/protocol/traininfoparser.h"
#include "core/domain/literals.h"
#include <QTime>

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

MidStationQuery::MidStationQuery()
{

}

MidStationQuery::~MidStationQuery()
{

}

int MidStationQuery::query()
{
    QPair<QString, QString> sta;

    if (pause) {
        return -1;
    }
    sta = midStation.nextStation();
    if (sta.first.isEmpty() || sta.second.isEmpty()) {
        return 0;
    }
    owner->query()->queryStationTicket(sta.first, sta.second);
    currentStation = sta;
    return 0;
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
            return owner->query()->queryFrozenTrain(trainLabel);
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

MidTrainQuery::MidTrainQuery()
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
    SessionData *sessionData = &owner->sessionData();

    if (trainInfo.size() < 3) {
        return -1;
    }

    trainInfo[0] = trainNoMap.value(trainInfo[0]);
    // stationName to stationCode
    trainInfo[1] = sessionData->getStaCode()->value(trainInfo[1]);
    trainInfo[2] = sessionData->getStaCode()->value(trainInfo[2]);
    trainInfo.push_back(AppConfig::instance().snapshot()->getUserConfig().tourDate);
    owner->query()->queryTrainStopStation(trainInfo, EQUERYSTOPSTATIONANALYSIS);
    return 0;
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
        SessionData *sessionData = &owner->sessionData();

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
                     owner->sessionData().getStaCode()->value(currentTrain[2]));
    }

    return 0;
}
