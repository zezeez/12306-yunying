#include "core/analysis/analysis.h"

#include "core/analysis/selection_context.h"
#include "core/domain/data_types.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/domain/train_fields.h"
#include "core/domain/train_prefix.h"

#include <QDebug>
#include <QStringList>
#include <utility>

// 余票矩阵的列数来自席别表；列号由 core::SeatTypeCatalog::ticketIndex() 统一换算，
// 不再在本文件里按“枚举值 - EGGNUM”现算。
constexpr int TICKETSIZE = core::SeatTypeCatalog::kTicketColumns;

namespace core {
bool timeInRange(const TrainPrioSetting &prio, int hour, int minute)
{
    const TimeRange &range = prio.timeRange;
    if (hour < range.beginHour || hour > range.endHour) {
        return false;
    }
    if (range.beginHour == range.endHour) {
        return minute >= range.beginMinute && minute <= range.endMinute;
    }
    if (hour == range.beginHour) {
        return minute >= range.beginMinute;
    }
    if (hour == range.endHour) {
        return minute <= range.endMinute;
    }
    return true;
}
}  // namespace core

int seatTypeNameToTicketIndex(const QList<QString> &seatTypeStrList, QVector<int> &seatType)
{
    // 名字 → 余票矩阵列号。表在 core::SeatTypeCatalog 里，这里不再维护第二份。
    for (const QString &s : seatTypeStrList) {
        const core::SeatTypeInfo *info = core::SeatTypeCatalog::byName(s);
        if (info) {
            seatType.append(core::SeatTypeCatalog::ticketIndex(int(info->field)));
        }
    }

    return seatType.size();
}

QString ticketIndexToSeatTypeName(int ticketIndex)
{
    return core::SeatTypeCatalog::nameOfTicketIndex(ticketIndex);
}

QChar ticketIndexToCode(int ticketIndex)
{
    const core::SeatTypeInfo *info = core::SeatTypeCatalog::byTicketIndex(ticketIndex);
    return info ? info->submitCode : QChar('0');
}

QChar seatTypeNoToCode(enum TrainInfoEnum seatTypeNo)
{
    // 提交订单时的席别代码。历史实现是 14 个手写 if，其中「高级软卧」写成了
    // 'A'（高级动卧），与 ticketIndexToCode 的 '6' 冲突；现在统一取自席别表。
    return core::SeatTypeCatalog::submitCodeOfField(int(seatTypeNo));
}

QChar seatTypeNameToCode(const QString &seatTypeName)
{
    return core::SeatTypeCatalog::submitCodeOfName(seatTypeName);
}

QString seatTypeCodeToName(QChar code)
{
    return core::SeatTypeCatalog::nameOfSubmitCode(code);
}


Analysis::Analysis(const QVector<QStringList> &trainVec, const core::SelectionContext &selection)
    : trainInfoVec(core::trainRowsFromLists(trainVec)), m_sel(selection)
{
}

Analysis::~Analysis()
{

}

void Analysis::setAnalysisTrain(const QVector<QStringList> &trainVec)
{
    trainInfoVec = core::trainRowsFromLists(trainVec);
    trainTicketInfo.clear();
}

int Analysis::sufficientTicketPrioSelectTrain(const core::StationCodeMap &stationMap)
{
    ensureTicketInfo();
    int trainTicketNum, trainTicketNumMax, ticketMaxidx;
    QVector<int> selectSeatType;
    int selectSeatTypeSize = 0;
    const QList<QString> &selectedSeatTypeStrList = m_sel.seatTypes;
    Q_ASSERT(selectedSeatTypeStrList.size() <= TICKETSIZE);
    selectSeatTypeSize = seatTypeNameToTicketIndex(selectedSeatTypeStrList, selectSeatType);
    const QList<QString> &passengerList = m_sel.passengers;
    const QSet<QString> &selectedTrainSet = m_sel.selectedTrainSet;
    bool filterByCondition = false;
    bool subCondition = true;
    QString trainDesc;

    trainTicketNumMax = 0;
    ticketMaxidx = -1;

again:
    for (int i = 0; i < trainInfoVec.size(); i++) {
        const core::TrainRowFields &trainList = trainInfoVec[i];
        QVector<int> &ticketInfo = trainTicketInfo[i];
        if (trainList.empty() || ticketInfo.empty())
            continue;

        trainDesc = core::trainLabel(trainList[ESTATIONTRAINCODE], stationMap.value(trainList[EFROMSTATIONTELECODE]), stationMap.value(trainList[ETOSTATIONTELECODE]));
        // Currentlly frozened
        if (m_sel.trainFrozen(trainDesc)) {
            continue;
        }
        if (!selectedTrainSet.contains(trainDesc))
            continue;

        if (subCondition) {
            if (m_sel.grabSetting.trainPrio.preferGPrio &&
                !trainList[ESTATIONTRAINCODE].isEmpty() &&
                !core::isHighSpeed(trainList[ESTATIONTRAINCODE].at(0))) {
                filterByCondition = true;
                continue;
            }
            if (m_sel.grabSetting.trainPrio.preferDPrio &&
                !trainList[ESTATIONTRAINCODE].isEmpty() &&
                trainList[ESTATIONTRAINCODE][0] != 'D') {
                filterByCondition = true;
                continue;
            }
            if (m_sel.grabSetting.trainPrio.preferTimeRangePrio) {
                QStringList timeList = trainList[ESTARTTIME].split(":");
                int trainHour = timeList.size() > 0 ? timeList[0].toInt() : 0;
                int trainMinute = timeList.size() > 1 ? timeList[1].toInt() : 0;
                if (!core::timeInRange(m_sel.grabSetting.trainPrio, trainHour, trainMinute)) {
                    filterByCondition = true;
                    continue;
                }
            }
        }
        trainTicketNum = 0;
        for (int j = 0; j < selectSeatTypeSize; j++) {
            if (ticketInfo[selectSeatType[j]] > 0) {
                trainTicketNum += ticketInfo[selectSeatType[j]];
            }
        }
        if (trainTicketNum > trainTicketNumMax) {
            trainTicketNumMax = trainTicketNum;
            ticketMaxidx = i;
        }
    }
    if (filterByCondition && ticketMaxidx == -1 && subCondition) {
        subCondition = false;
        goto again;
    }
    if (!m_sel.grabSetting.ticketSetting.partialSubmit) {
        return trainTicketNumMax >= passengerList.size() ? ticketMaxidx : -1;
    } else {
        return ticketMaxidx;
    }
}

int Analysis::strictTrainPrioSelectTrain(const core::StationCodeMap &stationMap)
{
    ensureTicketInfo();
    int trainTicketNum;
    QVector<int> selectSeatType;
    int selectSeatTypeSize = 0;
    int partialTicketMax = 0;
    int partialTicketMaxIndex = -1;
    int j;
    const QList<QString> selectedSeatTypeStrList = m_sel.seatTypes;
    Q_ASSERT(selectedSeatTypeStrList.size() <= TICKETSIZE);
    selectSeatTypeSize = seatTypeNameToTicketIndex(selectedSeatTypeStrList, selectSeatType);
    const QList<QString> &selectedTrain = m_sel.selectedTrainList;
    const QList<QString> &passengerList = m_sel.passengers;
    QString s;
    QHash<QString, int> trainInfoHash;
    bool partial = m_sel.grabSetting.ticketSetting.partialSubmit;

    for (j = 0; j < trainInfoVec.size(); j++) {
        const core::TrainRowFields &trainInfo = trainInfoVec[j];
        s = core::trainLabel(trainInfo[ESTATIONTRAINCODE], stationMap.value(trainInfo[EFROMSTATIONTELECODE]), stationMap.value(trainInfo[ETOSTATIONTELECODE]));
        trainInfoHash.insert(s, j);
    }

    for (int i = 0; i < selectedTrain.size(); i++) {
        const QString &trainDesc = selectedTrain[i];
        // Currentlly frozened
        if (m_sel.trainFrozen(trainDesc)) {
            continue;
        }
        j = trainInfoHash.value(trainDesc, -1);
        if (j == -1) {
            continue;
        }

        trainTicketNum = 0;
        for (int k = 0; k < selectSeatTypeSize; k++) {
            if (trainTicketInfo[j][selectSeatType[k]] > 0) {
                trainTicketNum += trainTicketInfo[j][selectSeatType[k]];
            }
        }
        if (trainTicketNum >= passengerList.size()) {
            return j;
        }
        if (partial) {
            if (trainTicketNum > partialTicketMax) {
                partialTicketMax = trainTicketNum;
                partialTicketMaxIndex = j;
            }
        }
    }

    return partialTicketMaxIndex;
}

int Analysis::strictTravelTimePrioSelectTrain(const core::StationCodeMap &stationMap)
{
    ensureTicketInfo();
    int trainTicketNum;
    QVector<int> selectSeatType;
    int selectSeatTypeSize = 0;
    int partialTicketMax = 0;
    int partialTicketMaxIdx = -1;
    int travelTimeShortestIdx = -1;
    const QList<QString> &selectedSeatTypeStrList = m_sel.seatTypes;
    Q_ASSERT(selectedSeatTypeStrList.size() <= TICKETSIZE);
    selectSeatTypeSize = seatTypeNameToTicketIndex(selectedSeatTypeStrList, selectSeatType);
    const QSet<QString> &selectedTrainSet = m_sel.selectedTrainSet;
    const QList<QString> &passengerList = m_sel.passengers;
    int travelTimeHour;
    int travelTimeMinute;
    int travelTimeShortestHour = INT_MAX;
    int travelTimeShortestMinute = INT_MAX;
    QStringList travelTimeStrList;
    bool partial = m_sel.grabSetting.ticketSetting.partialSubmit;

    for (int i = 0; i < trainInfoVec.size(); i++) {
        const core::TrainRowFields &trainList = trainInfoVec[i];
        if (trainList.empty() || trainTicketInfo[i].empty())
            continue;
        QString trainDesc = core::trainLabel(trainList[ESTATIONTRAINCODE], stationMap.value(trainList[EFROMSTATIONTELECODE]), stationMap.value(trainList[ETOSTATIONTELECODE]));
        // Currentlly frozened
        if (m_sel.trainFrozen(trainDesc)) {
            continue;
        }
        if (!selectedTrainSet.contains(trainDesc))
            continue;
        trainTicketNum = 0;
        for (int j = 0; j < selectSeatTypeSize; j++) {
            if (trainTicketInfo[i][selectSeatType[j]] > 0) {
                trainTicketNum += trainTicketInfo[i][selectSeatType[j]];
            }
        }
        if (trainTicketNum >= passengerList.size()) {
            travelTimeStrList = trainList[ESPENDTIME].split(':', Qt::SkipEmptyParts);
            travelTimeHour = travelTimeStrList.length() > 0 ? travelTimeStrList[0].toInt() : INT_MAX;
            travelTimeMinute = travelTimeStrList.length() > 1 ? travelTimeStrList[1].toInt() : INT_MAX;
            if (travelTimeHour < travelTimeShortestHour ||
                (travelTimeHour == travelTimeShortestHour &&
                travelTimeMinute < travelTimeShortestMinute)) {
                travelTimeShortestHour = travelTimeHour;
                travelTimeShortestMinute = travelTimeMinute;
                travelTimeShortestIdx = i;
            }
        }
        if (partial) {
            if (trainTicketNum > partialTicketMax) {
                partialTicketMax = trainTicketNum;
                partialTicketMaxIdx = i;
            }
        }
    }
    return travelTimeShortestIdx != -1 ? travelTimeShortestIdx : partialTicketMaxIdx;
}

int Analysis::strictStartTimePrioSelectTrain(const core::StationCodeMap &stationMap, const QString &trainCode,
                                             const QList<QString> &selectedSeatTypeStrList,
                                             const QSet<QString> &selectedTrainSet, int passengerCount)
{
    ensureTicketInfo();
    int trainTicketNum;
    QVector<int> selectSeatType;
    int selectSeatTypeSize = 0;
    int partialTicketMax = 0;
    int partialTicketMaxIdx = -1;
    Q_ASSERT(selectedSeatTypeStrList.size() <= TICKETSIZE);
    selectSeatTypeSize = seatTypeNameToTicketIndex(selectedSeatTypeStrList, selectSeatType);
    bool partial = m_sel.grabSetting.ticketSetting.partialSubmit;

    for (int i = 0; i < trainInfoVec.size(); i++) {
        const core::TrainRowFields &trainList = trainInfoVec[i];
        if (trainList.empty() || trainTicketInfo[i].empty())
            continue;
        QString trainDesc = core::trainLabel(trainList[ESTATIONTRAINCODE], stationMap.value(trainList[EFROMSTATIONTELECODE]), stationMap.value(trainList[ETOSTATIONTELECODE]));
        // Currentlly frozened
        if (m_sel.trainFrozen(trainDesc)) {
            continue;
        }
        if (trainCode.isEmpty()) {
            if (!selectedTrainSet.contains(trainDesc)) {
                continue;
            }
        } else {
            if (trainList[ESTATIONTRAINCODE] != trainCode) {
                continue;
            }
        }

        trainTicketNum = 0;
        for (int j = 0; j < selectSeatTypeSize; j++) {
            if (trainTicketInfo[i][selectSeatType[j]] > 0) {
                trainTicketNum += trainTicketInfo[i][selectSeatType[j]];
            }
        }
        if (trainTicketNum >= passengerCount) {
            return i;
        }
        if (partial) {
            if (trainTicketNum > partialTicketMax) {
                partialTicketMax = trainTicketNum;
                partialTicketMaxIdx = i;
            }
        }
    }

    return partialTicketMaxIdx;
}

void Analysis::initTrainTicketInfo()
{
    trainTicketInfo.clear();
    trainTicketInfo.resize(trainInfoVec.size());
    QVector<int> trainSeatTypeDataNum = {
                                         ESWZNUM,
                                         ETZNUM,
                                         EGGNUM,
                                         EZYNUM,
                                         EZENUM,
                                         EGRNUM,
                                         ERWNUM,
                                         ESRRBNUM,
                                         EYWNUM,
                                         ERZNUM,
                                         EYZNUM,
                                         EWZNUM,
                                         EQTNUM
    };
    for (int i = 0; i < trainInfoVec.size(); i++) {
        const core::TrainRowFields &trainList = trainInfoVec[i];
        QVector<int> ticketVec;
        ticketVec.resize(TICKETSIZE);
        for (auto &seatTypeNum : trainSeatTypeDataNum) {
            ticketVec[core::SeatTypeCatalog::ticketIndex(seatTypeNum)] = trainList[seatTypeNum] == QStringLiteral("有") ? 100 :
                                                !trainList[seatTypeNum].isEmpty() && trainList[seatTypeNum] != QStringLiteral("无") &&
                                                trainList[seatTypeNum] != QStringLiteral("*") ?
                                                trainList[seatTypeNum].toInt() : !trainList[seatTypeNum].isEmpty() &&
                                                trainList[seatTypeNum] == _("无") ? 0 : -1;
        }

        trainTicketInfo[i] = ticketVec;
    }
}

void Analysis::ensureTicketInfo()
{
    if (trainTicketInfo.size() != trainInfoVec.size())
        initTrainTicketInfo();
}

void Analysis::sufficientSeatTypePrioSelectSeatType(const QVector<int> &selectSeatType,
                                                  QVector<std::pair<int, int>> &seatVec, int trainNoIdx,
                                                  int passengerSize, bool silent)
{
    ensureTicketInfo();
    if (trainNoIdx < 0 || trainNoIdx >= trainTicketInfo.size())
        return;
    int ticketSeatMax = 0;
    int ticketSeatTypeMax = 0;
    int selectSeatTypeSize = selectSeatType.size();
    // 余票矩阵是只读输入：本次选择在本地预算上扣减，同一份解析结果重复调用
    // 得到相同答案（旧实现直接改 trainTicketInfo，第二次调用会选到别的席别）。
    QVector<int> budget = trainTicketInfo[trainNoIdx];

    if (!silent)
        m_sel.logOutput(_("正在选择席别，使用规则：余票充足的席别优先提交"));
    for (int j = 0; j < selectSeatTypeSize; j++) {
        int ticketNum = budget[selectSeatType[j]];
        if (ticketNum > ticketSeatMax) {
            ticketSeatMax = ticketNum;
            ticketSeatTypeMax = selectSeatType[j];
        }
    }
    if (ticketSeatMax) {
        seatVec.push_back(std::pair(ticketSeatTypeMax, ticketSeatMax > passengerSize ?
                                                           passengerSize : ticketSeatMax));
        budget[ticketSeatTypeMax] -= ticketSeatMax;
        if (!silent)
            m_sel.logOutput(_("已选择席别%1, 余票%2").arg(ticketIndexToSeatTypeName(ticketSeatTypeMax),
                                                          ticketSeatMax == 100 ?
                                                              _("充足") : _("%1张").arg(ticketSeatMax)));
    }
    // 座位最多的席别余票仍然不足，选择第二个席别（比如二等座，一等座）
    if (ticketSeatMax < passengerSize) {
        int remain = passengerSize - ticketSeatMax;
        for (int j = 0; j < selectSeatTypeSize; j++) {
            int ticketNum = budget[selectSeatType[j]];
            if (ticketNum > 0) {
                seatVec.push_back(std::pair(selectSeatType[j], ticketNum > remain ?
                                                                   remain : ticketNum));
                if (!silent)
                    m_sel.logOutput(_("已选择席别%1, 余票%2").arg(ticketIndexToSeatTypeName(selectSeatType[j]),
                                                                  ticketNum == 100 ?
                                                                      _("充足") : _("%1张").arg(ticketNum)));
                remain -= ticketNum;
                if (remain <= 0) {
                    break;
                }
            }
        }
        // remain还大于0的话说明勾选了余票不足部分提交
        if (remain > 0) {
            if (!silent)
                m_sel.logOutput(_("当前车次已选席别余票不足，已开启余票不足自动提交，继续提交..."));
        }
    }
}

void Analysis::strictPriceLowToHighSelectSeatType(const QVector<int> &selectSeatType, QVector<int> priceLowToHigh,
                                                  QVector<std::pair<int, int>> &seatVec, int trainNoIdx,
                                                  int passengerSize, bool silent)
{
    ensureTicketInfo();
    if (trainNoIdx < 0 || trainNoIdx >= trainTicketInfo.size())
        return;
    int priceLowToHighSize = priceLowToHigh.size();
    int remain = passengerSize;
    int i;
    for (i = 0; i < priceLowToHighSize; i++) {
        if (selectSeatType.contains(priceLowToHigh[i])) {
            int ticketNum = trainTicketInfo[trainNoIdx][priceLowToHigh[i]];
            if (ticketNum > 0) {
                seatVec.push_back(std::pair(priceLowToHigh[i], ticketNum > remain ?
                                                                   remain : ticketNum));
                if (!silent)
                    m_sel.logOutput(_("已选择席别%1, 余票%2").arg(ticketIndexToSeatTypeName(priceLowToHigh[i]),
                                                                  ticketNum == 100 ?
                                                                      _("充足") : _("%1张").arg(ticketNum)));
                remain -= ticketNum;
                if (remain <= 0) {
                    break;
                }
            }
        }
    }
    // remain还大于0的话说明勾选了余票不足部分提交
    if (remain > 0) {
        if (!silent)
            m_sel.logOutput(_("当前车次已选席别余票不足，已开启余票不足自动提交，继续提交..."));
    }
}

QVector<std::pair<int, int>> Analysis::trainSelectSeatType(int trainNoIdx, bool silent,
                                                           const QList<QString> &selectedSeatTypeStrList,
                                                           int passengerCount, QStringList &messages)
{
    ensureTicketInfo();
    QVector<int> selectSeatType;
    int selectSeatTypeSize = 0;
    Q_ASSERT(selectedSeatTypeStrList.size() <= TICKETSIZE);
    selectSeatTypeSize = seatTypeNameToTicketIndex(selectedSeatTypeStrList, selectSeatType);
    QVector<std::pair<int, int>> seatVec;

    if (trainNoIdx >= 0 && trainNoIdx < trainTicketInfo.size()) {
        if (m_sel.grabSetting.seatTypePrio.sufficientSeatTypePrio) {
            sufficientSeatTypePrioSelectSeatType(selectSeatType, seatVec, trainNoIdx,
                                                 passengerCount, silent);
        } else if (m_sel.grabSetting.seatTypePrio.strictSeatTypePrio) {
            int remain = passengerCount;
            if (!silent)
                messages.append(_("正在选择席别，使用规则：按选中席别的顺序提交"));
            for (int j = 0; j < selectSeatTypeSize; j++) {
                int ticketNum = trainTicketInfo[trainNoIdx][selectSeatType[j]];
                if (ticketNum > 0) {
                    seatVec.push_back(std::pair(selectSeatType[j], ticketNum > remain ?
                                                                       remain : ticketNum));
                    if (!silent)
                        messages.append(_("已选择席别%1, 余票%2").arg(ticketIndexToSeatTypeName(selectSeatType[j]),
                                                                     ticketNum == 100 ?
                                                                         _("充足") : _("%1张").arg(ticketNum)));
                    remain -= ticketNum;
                    if (remain <= 0) {
                        break;
                    }
                }
            }
            // remain还大于0的话说明勾选了余票不足部分提交
            if (remain > 0) {
                if (!silent)
                    messages.append(_("当前车次已选席别余票不足，已开启余票不足自动提交，继续提交..."));
            }
        } else if (m_sel.grabSetting.seatTypePrio.priceLowSeatTypePrioWhensufficient) {
            QStringList priceLowToHighStrList = { _("无座"), _("硬座"), _("二等座"),
                                                  _("一等座"), _("优选一等座"), _("软座"), _("硬卧"),
                                                  _("特等座"), _("商务座"), _("软卧"), _("高级软卧"),
                                                  _("动卧") };
            QVector<int> priceLowToHigh;
            int priceLowToHighSize;
            int i;
            priceLowToHighSize = seatTypeNameToTicketIndex(priceLowToHighStrList, priceLowToHigh);
            if (!silent)
                messages.append(_("正在选择席别，使用规则：余票充足时价格低的席别优先提交"));
            for (i = 0; i < priceLowToHighSize; i++) {
                if (selectSeatType.contains(priceLowToHigh[i])) {
                    int ticketNum = trainTicketInfo[trainNoIdx][priceLowToHigh[i]];
                    // 余票充足，即显示为有
                    if (ticketNum == 100) {
                        seatVec.push_back(std::pair(priceLowToHigh[i], passengerCount));
                        if (!silent)
                            messages.append(_("已选择席别%1, 余票%2").arg(ticketIndexToSeatTypeName(priceLowToHigh[i]),
                                                                          ticketNum == 100 ?
                                                                              _("充足") : _("%1张").arg(ticketNum)));
                        break;
                    }
                }
            }
            if (i == priceLowToHighSize) {
                sufficientSeatTypePrioSelectSeatType(selectSeatType, seatVec, trainNoIdx,
                                                     passengerCount, silent);
            }
        } else if (m_sel.grabSetting.seatTypePrio.priceLowSeatTypePrio) {
            QStringList priceLowToHighStrList = { _("无座"), _("硬座"), _("二等座"),
                                                  _("一等座"), _("优选一等座"), _("软座"), _("硬卧"),
                                                  _("特等座"), _("商务座"), _("软卧"), _("高级软卧"),
                                                  _("动卧") };
            QVector<int> priceLowToHigh;
            seatTypeNameToTicketIndex(priceLowToHighStrList, priceLowToHigh);
            if (!silent)
                messages.append(_("正在选择席别，使用规则：价格低的席别优先提交"));
            strictPriceLowToHighSelectSeatType(selectSeatType, priceLowToHigh, seatVec,
                                               trainNoIdx, passengerCount, silent);
        } else {
            // m_sel.grabSetting.seatTypePrio.priceHighSeatTypePrio
            QStringList priceHighToLowStrList = { _("动卧"),  _("高级软卧"), _("软卧"), _("商务座"), _("特等座"),
                                                 _("硬卧"), _("软座"), _("优选一等座"), _("一等座"), _("二等座"), _("硬座"), _("无座")};
            QVector<int> priceHighToLow;
            seatTypeNameToTicketIndex(priceHighToLowStrList, priceHighToLow);
            if (!silent)
                messages.append(_("正在选择席别，使用规则：价格高的席别优先提交"));
            strictPriceLowToHighSelectSeatType(selectSeatType, priceHighToLow, seatVec,
                                               trainNoIdx, passengerCount, silent);
        }
    }
    return seatVec;
}

std::pair<QString, QString> Analysis::generateSubmitTicketInfo(int trainNoIdx, QVector<std::pair<int, int>> &seatVec,
                                                               QVector<QPair<QString, QChar>> &submitSeatType)
{
    ensureTicketInfo();
    const QStringList &passengerList = m_sel.passengers;
    QString submitTicketStr, oldPassengerTicketStr;
    QString passType;
    int j, idx;

    idx = 0;
    submitSeatType.clear();
    for (int i = 0; i < seatVec.size(); i++) {
        if (i >= passengerList.size())
            break;
        if (idx >= passengerList.size())
            break;
        int k;
        QChar code = ticketIndexToCode(seatVec[i].first);
        if (code == '0') {
            m_sel.logOutput(_("不支持的席别类型：") + ticketIndexToSeatTypeName(seatVec[i].first));
            continue;
        }
        // 无座
        if (code == 'W') {
            code = trainTicketInfo[trainNoIdx][core::SeatTypeCatalog::ticketIndex(EZENUM)] != -1 ? 'O' : '1';  // 二等座 : 硬座
        }
        for (k = 0; k < seatVec[i].second; k++) {
            if (idx >= passengerList.size())
                break;
            for (j = 0; j < m_sel.allPassengers.size(); j++) {
                if (m_sel.allPassengers[j].passName == passengerList[idx])
                    break;
            }
            if (j >= m_sel.allPassengers.size()) {
                idx++;
                continue;
            }
            submitSeatType.append(QPair<QString, QChar>(m_sel.allPassengers[j].passName, code));
            passType = m_sel.grabSetting.isStudent ? m_sel.allPassengers[j].passType :
                           m_sel.allPassengers[j].passType == _("3") ? _("1") : m_sel.allPassengers[j].passType;
            submitTicketStr.append(QStringLiteral("%1,0,%2,%3,%4,%5,%6,N,%7_").arg(code, passType,
                                                                                   m_sel.allPassengers[j].passName.toUtf8().toPercentEncoding(),
                                                                                   m_sel.allPassengers[j].passIdTypeCode,
                                                                                   m_sel.allPassengers[j].passIdNo,
                                                                                   m_sel.allPassengers[j].mobile,
                                                                                   m_sel.allPassengers[j].allEncStr));
            oldPassengerTicketStr.append(QStringLiteral("%1,%2,%3,%4_").arg(m_sel.allPassengers[j].passName.toUtf8().toPercentEncoding(),
                                                                            m_sel.allPassengers[j].passIdTypeCode,
                                                                            m_sel.allPassengers[j].passIdNo,
                                                                            passType));
            idx++;
        }
    }
    if (submitTicketStr.length() > 0)
        submitTicketStr.truncate(submitTicketStr.length() - 1);
    submitTicketStr.replace(QStringLiteral(","), QStringLiteral("%2C"));
    oldPassengerTicketStr.replace(QStringLiteral(","), QStringLiteral("%2C"));
    m_sel.logOutput(_("正在生成提交信息..."));

    return std::pair<QString, QString>(submitTicketStr, oldPassengerTicketStr);
}

int Analysis::analysisTrain(std::pair<QString, QString> &ticketStr, QVector<QPair<QString, QChar>> &submitSeatType, const core::StationCodeMap &stationMap)
{
    ensureTicketInfo();
    const QList<QString> &selectedSeatTypes = m_sel.seatTypes;
    const QSet<QString> &selectedTrains = m_sel.selectedTrainSet;
    int passengerCount = m_sel.passengers.size();
    int trainNoIdx = -1;
    int methodDescIdx = 0;

    if (m_sel.grabSetting.trainPrio.sufficientTicketPrio) {
        trainNoIdx = sufficientTicketPrioSelectTrain(stationMap);
        methodDescIdx = 0;
    } else if (m_sel.grabSetting.trainPrio.strictTrainPrio) {
        trainNoIdx = strictTrainPrioSelectTrain(stationMap);
        methodDescIdx = 1;
    } else if (m_sel.grabSetting.trainPrio.travelTimeShortPrio) {
        trainNoIdx = strictTravelTimePrioSelectTrain(stationMap);
        methodDescIdx = 2;
    } else if (m_sel.grabSetting.trainPrio.strictStartTimePrio) {
        trainNoIdx = strictStartTimePrioSelectTrain(stationMap, QString(), selectedSeatTypes,
                                                    selectedTrains, passengerCount);
        methodDescIdx = 3;
    }
    if (trainNoIdx != -1) {
        QStringList methodDesc = { _("检测到可预订的已选中车次，使用规则：余票充足的车次优先提交"),
                                   _("检测到可预订的已选中车次，使用规则：按选中车次的顺序提交"),
                                   _("检测到可预订的已选中车次，使用规则：行程时间短的车次优先提交"),
                                   _("检测到可预订的已选中车次，使用规则：按列车发车时间顺序提交")
        };
        QString startStation, endStation;
        m_sel.logOutput(methodDesc[methodDescIdx]);
        startStation = stationMap.value(trainInfoVec[trainNoIdx][ESTARTSTATIONTELECODE]);
        endStation = stationMap.value(trainInfoVec[trainNoIdx][EENDSTATIONTELECODE]);
        m_sel.logOutput(_("已选中车次%1 始发站：%2, 终点站：%3, 出发站：%4, 到达站：%5, 出发时间：%6, 到达时间：%7, 历时：%8")
                        .arg(trainInfoVec[trainNoIdx][ESTATIONTRAINCODE],
                            startStation,
                            endStation,
                            stationMap.value(trainInfoVec[trainNoIdx][EFROMSTATIONTELECODE]),
                            stationMap.value(trainInfoVec[trainNoIdx][ETOSTATIONTELECODE]),
                            trainInfoVec[trainNoIdx][ESTARTTIME],
                            trainInfoVec[trainNoIdx][EARRIVETIME],
                            trainInfoVec[trainNoIdx][ESPENDTIME]));
        QStringList messages;
        QVector<std::pair<int, int>> seatVec = trainSelectSeatType(trainNoIdx, false,
                                                                   selectedSeatTypes,
                                                                   passengerCount, messages);
        for (const QString &message : messages) {
            m_sel.logOutput(message);
        }
        ticketStr = generateSubmitTicketInfo(trainNoIdx, seatVec, submitSeatType);
    }
    return trainNoIdx;
}

int Analysis::analysisOneTrain(QVector<std::pair<int, int>> &seatVec, const core::StationCodeMap &stationMap,
                               const QString &trainCode, const QList<QString> &selectedSeatTypes,
                               int passengerCount)
{
    ensureTicketInfo();
    int trainNoIdx = -1;

    trainNoIdx = strictStartTimePrioSelectTrain(stationMap, trainCode, selectedSeatTypes,
                                                QSet<QString>(), passengerCount);
    if (trainNoIdx != -1) {
        QStringList messages;
        seatVec = trainSelectSeatType(trainNoIdx, true, selectedSeatTypes,
                                      passengerCount, messages);
    }
    return trainNoIdx;
}

bool Analysis::mayCandidate(const core::StationCodeMap &stationMap, const QString &date,
                            const QList<QString> &selectedSeatTypeList,
                            const QSet<QString> &selectedTrainSet, QStringList &messages,
                            struct CandidateDateInfo *candidateInfo)
{
    ensureTicketInfo();
    bool ret = false;
    int i, j;
    int trainInfoVecSize = trainInfoVec.size();
    QVector<int> selectSeatType;
    int selectSeatTypeSize = seatTypeNameToTicketIndex(selectedSeatTypeList, selectSeatType);
    struct CandidateDateInfo dInfo;

    for (i = 0; i < trainInfoVecSize; i++) {
        const core::TrainRowFields &trainList = trainInfoVec[i];
        // 防御性契约：调用方绕过解析器直接塞行时，宁可整行跳过，
        // 也不要按越界下标去判断「是不是候补车次」。
        if (!trainList.satisfies(core::kTrainRowSeatFields)) {
            qWarning() << "skip candidate row: needs" << core::kTrainRowSeatFields
                       << "fields, got" << trainList.size();
            continue;
        }
        if (trainList[ESECRETSTR].isEmpty()) {
            continue;
        }
        if (trainList[ECANDIDATETRAINFLAG] != _("1")) {
            continue;
        }
        QString trainDesc = core::trainLabel(trainList[ESTATIONTRAINCODE], stationMap.value(trainList[EFROMSTATIONTELECODE]), stationMap.value(trainList[ETOSTATIONTELECODE]));
        if (!selectedTrainSet.contains(trainDesc)) {
            continue;
        }
        struct CandidateTrainInfo tInfo;
        for (j = 0; j < selectSeatTypeSize; j++) {
            // 其他 and 无座
            if (selectSeatType[j] == core::SeatTypeCatalog::ticketIndex(EQTNUM) ||
                selectSeatType[j] == core::SeatTypeCatalog::ticketIndex(EWZNUM)) {
                continue;
            }
            if (trainTicketInfo[i][selectSeatType[j]] == 0 ||
                (trainTicketInfo[i][selectSeatType[j]] != -1 && m_sel.candidateSetting.forceCandidate)) {
                // 用列下标反查提交码，避免“未知席别名被跳过”后与名称列表错位
                QChar code = ticketIndexToCode(selectSeatType[j]);
                if (code != '0') {
                    if (trainList[ECANDIDATESEATLIMIT].contains(code)) {
                        messages.append(_("当前%1车次%2席别提交的候补订单较多，跳过...")
                                            .arg(trainList[ESTATIONTRAINCODE],
                                                 ticketIndexToSeatTypeName(selectSeatType[j])));
                        continue;
                    }
                    tInfo.trainCode = trainList[ESTATIONTRAINCODE];
                    tInfo.secretStr = trainList[ESECRETSTR];
                    tInfo.seatType.append(code);
                    m_sel.recordCandidateSeatType(code);
                }
            }
        }
        dInfo.train.append(tInfo);
        dInfo.date = date;
        dInfo.hasUpdate = true;
    }
    if (!dInfo.train.isEmpty()) {
        if (candidateInfo) {
            *candidateInfo = dInfo;
        }
        ret = true;
    }
    return ret;
}
