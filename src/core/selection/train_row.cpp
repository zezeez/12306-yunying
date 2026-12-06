#include "core/selection/train_row.h"
#include "core/domain/train_prefix.h"

#include "core/selection/analysis.h"
#include "core/domain/seat_type_catalog.h"
#include "core/protocol/train_row_fields.h"
#include "core/domain/literals.h"
#include "core/domain/train_fields.h"

#include <QChar>
#include <QHash>
#include <QPair>
#include <optional>

namespace core {

namespace {

// 席别列顺序、票价字母到列的映射、席别提交码都来自 core::SeatTypeCatalog，
// 本文件不再维护平行表。

SeatAvailability availabilityOf(const QString &text)
{
    if (text == _("有")) {
        return SeatAvailability::Available;
    }
    if (text == _("无")) {
        return SeatAvailability::NoneLeft;
    }
    if (text == _("--")) {
        return SeatAvailability::Dash;
    }
    if (text == _("候补")) {
        return SeatAvailability::Candidate;
    }
    return SeatAvailability::Other;
}

TrainSeatCell *lastCellForBucket(TrainRow &row, core::PriceBucket bucket)
{
    for (int i = static_cast<int>(row.seats.size() - 1); i >= 0; --i) {
        if (row.seats.at(i).bucket == bucket) {
            return &row.seats[i];
        }
    }
    return nullptr;
}

TrainSeatCell *ensureCellForBucket(TrainRow &row, core::PriceBucket bucket)
{
    if (TrainSeatCell *cell = lastCellForBucket(row, bucket)) {
        return cell;
    }
    TrainSeatCell cell;
    cell.bucket = bucket;
    row.seats.append(cell);
    return &row.seats.last();
}

// 跨天天数：到达时刻 = 出发时刻 + 历时，跨过一个 24 点就算一天。
int spendDaysOf(const core::TrainRowFields &trainInfo)
{
    const QStringList start = trainInfo[ESTARTTIME].split(':');
    const QStringList duration = trainInfo[ESPENDTIME].split(':');
    if (start.size() < 2 || duration.size() < 2) {
        return 0;
    }
    int hours = start.at(0).toInt() + duration.at(0).toInt();
    if (start.at(1).toInt() + duration.at(1).toInt() > 59) {
        ++hours;
    }
    int days = 0;
    while (hours - 24 >= 0) {
        hours -= 24;
        ++days;
    }
    return days;
}

void buildSeatCells(TrainRow &row, const core::TrainRowFields &trainInfo)
{
    const QString& secret = trainInfo[ESECRETSTR];
    const bool candidateTrain = trainInfo[ECANDIDATETRAINFLAG] == _("1");
    const QString& candidateLimit = trainInfo[ECANDIDATESEATLIMIT];

    for (const auto &seatTypeData : core::SeatTypeCatalog::displayBuckets()) {
        const core::PriceBucket bucket = seatTypeData.first;
        const TrainInfoEnum field = seatTypeData.second;

        // 原件这里写的是 if (列号 == ESWZNUM)，列号与字段号永远不相等，
        // 因此"商务座为空就跳过"的分支从未生效——这一列始终会写入（空值显示 "--"）。
        // 重构保持现有显示行为，不顺手改变表格长相。
        const QString& raw = trainInfo[field];
        QString text = raw.isEmpty() ? _("--") : raw;
        bool canCandidate = false;

        if (!secret.isEmpty() && candidateTrain && text == _("无")
            && field != EWZNUM && field != EQTNUM) {
            text = _("候补");
            const QChar code = core::SeatTypeCatalog::submitCodeOfField(int(field));
            if (code != QLatin1Char('0') && !candidateLimit.contains(code)) {
                canCandidate = true;
            }
        }

        TrainSeatCell cell;
        cell.bucket = bucket;
        cell.text = text;
        cell.state = availabilityOf(text);
        cell.candidateAllowed = canCandidate;
        cell.hasText = true;
        row.seats.append(cell);
    }
}

// 票价串是 10 个字符一组：席别字母 + 5 位价格(角) + 4 位余票数。
// 余票数 >= 3000 表示"无座"，其余落在字母对应的席别列上。
void applyPrices(TrainRow &row, const QString &priceInfo, bool showPrice)
{
    for (int j = 0; j + 10 <= priceInfo.size(); j += 10) {
        const QChar code = priceInfo.at(j);
        const double price = priceInfo.sliced(j + 1, 5).toInt() / 10.0;
        const int remaining = priceInfo.sliced(j + 6, 4).toInt();
        const std::optional<core::PriceBucket> bucket =
            core::SeatTypeCatalog::bucketOfPriceCode(code);

        if (bucket.has_value()) {
            TrainSeatCell *cell = ensureCellForBucket(row, *bucket);
            cell->hasPrice = true;
            cell->price = price;
            cell->showPrice = showPrice;
        } else if (remaining < 3000) {
            TrainSeatCell *cell = ensureCellForBucket(row, core::PriceBucket::Other);
            cell->hasPrice = true;
            cell->price = price;
            cell->showPrice = showPrice;
        }

        if (remaining >= 3000) {
            TrainSeatCell *cell = ensureCellForBucket(row, core::PriceBucket::NoSeat);
            cell->hasPrice = true;
            cell->price = price;
            cell->showPrice = showPrice;
        }
    }
}

QString remarkOf(const core::TrainRowFields &trainInfo)
{
    QString text = trainInfo[ETEXTINFO];
    if (text == _("预订")) {
        return text;
    }
    if (text.endsWith(_("<br/>"))) {
        text.remove(_("<br/>"));
    }
    if (text.endsWith(_("起售"))) {
        text.remove(_("起售"));
    }
    return text;
}

TrainRow rowFromTrain(const core::TrainRowFields &trainInfo, const core::StationCodeMap &stationMap,
                      const TrainRowRequest &request)
{
    TrainRow row;
    row.trainCode = trainInfo[ESTATIONTRAINCODE].isEmpty() ? _("--")
                                                           : trainInfo[ESTATIONTRAINCODE];
    row.trainNo = trainInfo[ETRAINNO];
    row.fromStationCode = trainInfo[EFROMSTATIONTELECODE];
    row.toStationCode = trainInfo[ETOSTATIONTELECODE];
    row.fromStationName = stationMap.value(row.fromStationCode);
    row.toStationName = stationMap.value(row.toStationCode);
    row.fromIsStart = row.fromStationCode == trainInfo[ESTARTSTATIONTELECODE];
    row.toIsEnd = row.toStationCode == trainInfo[EENDSTATIONTELECODE];
    row.startTime = trainInfo[ESTARTTIME];
    row.arriveTime = trainInfo[EARRIVETIME];
    row.duration = trainInfo[ESPENDTIME];
    row.remark = remarkOf(trainInfo);
    row.spendDays = request.wantExtras ? spendDaysOf(trainInfo) : -1;
    const QStringList typeFlags = trainInfo[EDWFLAG].split('#');
    row.fuxing = typeFlags.size() > 1 && typeFlags.at(1) == _("1");
    row.zineng = !typeFlags.isEmpty() && typeFlags.first() == _("5");
    row.donggan = typeFlags.size() > 5 && typeFlags.at(5) == _("D");
    row.listable = request.wantExtras;

    buildSeatCells(row, trainInfo);
    if (request.wantExtras) {
        applyPrices(row, trainInfo[EYPINFONEW], request.showPrice);
    }
    return row;
}

} // namespace

// 表格行转"可选车次"：键与展示文本都在 core 生成，
// 界面拿到的两个串必然同源，不会再出现键与展示文本各拼各的。
TrainChoice TrainRow::choice() const
{
    TrainChoice choice;
    choice.code = trainCode;
    choice.from = fromStationName;
    choice.to = toStationName;
    choice.startTime = startTime;
    choice.arriveTime = arriveTime;
    choice.duration = duration;
    choice.trainNo = trainNo;
    return choice;
}

TrainRowResult TrainRowBuilder::build(const QVector<QStringList> &trains,
                                      const core::StationCodeMap &stationMap,
                                      const TrainRowRequest &request)
{
    TrainRowResult result;
    result.totalCount = static_cast<int>(trains.size());
    result.shownCount = static_cast<int>(trains.size());

    for (const QStringList &rawTrain : trains) {
        // 字段不全的响应直接跳过，宁可少一行也不读越界。
        // TrainRowFields 的 operator[] 另有边界检查，这里是"整行可用"的契约。
        const core::TrainRowFields trainInfo(rawTrain);
        if (!trainInfo.satisfies(int(ETRAININFOMAX))) {
            continue;
        }

        const QStringList typeFlags = trainInfo[EDWFLAG].split(QLatin1Char('#'));
        const bool isFunXing = typeFlags.size() > 1 && typeFlags.at(1) == _("1");
        const bool isZiNeng = !typeFlags.isEmpty() && typeFlags.first() == _("5");
        const bool isDongGan = typeFlags.size() > 5 && typeFlags.at(5) == _("D");

        // 车次类型过滤：先看"复兴/智能/动感"三个开关，再看车次字头，最后看"其他"。
        // 字头到分组键的映射集中在 core::trainFilterKey（新版车次编排新增 X/S/N/V/Y）。
        const QChar prefixChar = trainInfo[ESTATIONTRAINCODE].isEmpty()
                                     ? QChar()
                                     : core::trainFilterKey(trainInfo[ESTATIONTRAINCODE].at(0));
        const int prefix = prefixChar.isNull() ? 0 : prefixChar.toLatin1();
        const bool matchedSpecial = (request.typeShown('5') && isZiNeng)
                                    || (request.typeShown('1') && isFunXing)
                                    || (request.typeShown('d') && isDongGan);
        if (!matchedSpecial && !request.typeShown(prefix) && !request.typeShown('O')) {
            --result.shownCount;
            continue;
        }

        // 出发时间过滤，[startHour, endHour)。
        if (request.startHour != 0 || request.endHour != 24) {
            const QStringList timeParts = trainInfo[ESTARTTIME].split(':');
            if (!timeParts.isEmpty()) {
                const int hour = timeParts.at(0).toInt();
                if (hour < request.startHour || hour >= request.endHour) {
                    --result.shownCount;
                    continue;
                }
            }
        }

        // 同城站过滤（只影响表格显示）：12306 按城市查票时会返回同城其它站的车次，
        // 这里要求出发站名和到达站名都与查询站名精确相等。站名取自查询回包的
        // stationMap（三字码→站名），与用户输入的站名是同一套中文写法。
        if (request.filterSameCityStation && !request.fromStationName.isEmpty()
            && !request.toStationName.isEmpty()) {
            if (stationMap.value(trainInfo[EFROMSTATIONTELECODE]) != request.fromStationName
                || stationMap.value(trainInfo[ETOSTATIONTELECODE]) != request.toStationName) {
                --result.shownCount;
                continue;
            }
        }

        if (request.wantBookableCount && trainInfo[ECANWEBBUY] == _("Y")) {
            ++result.bookableCount;
        }

        // 运行图调整的车次不能订，单独收集，排在表格末尾。
        if (trainInfo[ECONTROLLEDTRAINFLAG] == _("1")
            || trainInfo[ECONTROLLEDTRAINFLAG] == _("2")) {
            TrainRow row;
            row.trainCode = trainInfo[ESTATIONTRAINCODE].isEmpty()
                                ? _("--")
                                : trainInfo[ESTATIONTRAINCODE];
            row.fromStationName = stationMap.value(trainInfo[EFROMSTATIONTELECODE]);
            row.toStationName = stationMap.value(trainInfo[ETOSTATIONTELECODE]);
            row.remark = trainInfo[ETEXTINFO];
            row.remarkShowsButton = false;
            row.invalid = true;
            result.invalidRows.append(row);
            continue;
        }

        result.rows.append(rowFromTrain(trainInfo, stationMap, request));
    }

    return result;
}

} // namespace core
