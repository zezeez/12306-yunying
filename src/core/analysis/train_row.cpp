#include "core/analysis/train_row.h"
#include "core/domain/train_prefix.h"

#include "core/analysis/analysis.h"
#include "core/domain/data_types.h"
#include "core/domain/literals.h"
#include "core/domain/seat_codes.h"
#include "core/domain/train_fields.h"

#include <QChar>
#include <QHash>
#include <QPair>

namespace core {

namespace {

// 席别列的顺序就是表格里的列顺序；同一列可能出现两次（特等座/商务座）。
// 顺序必须和 MainWindow 里表的列顺序一致，否则值会写到错误的格子里。
const QVector<QPair<int, TrainInfoEnum>> &seatColumns()
{
    static const QVector<QPair<int, TrainInfoEnum>> table = {
        {ESPECIALSEATCOL, ETZNUM},
        {ESPECIALSEATCOL, ESWZNUM},
        {EPRIFIRSTPRISEATCOL, EGGNUM},
        {EFIRSTPRISEATCOL, EZYNUM},
        {ESECONDPRISEATCOL, EZENUM},
        {EADVSOFTCROUCHCOL, EGRNUM},
        {ESOFTCROUCHCOL, ERWNUM},
        {EHARDCROUCHCOL, EYWNUM},
        {ESOFTSEATCOL, ERZNUM},
        {EHARDSEATCOL, EYZNUM},
        {ENOSEATCOL, EWZNUM},
        {EOTHERCOL, EQTNUM}
    };
    return table;
}

// 票价字符串里的席别字母 -> 表格列。未登记的字母返回 0，调用方按"其他"处理。
int priceColumn(QChar code)
{
    // 静态初始化一次（C++11 起由编译器保证线程安全），不再用函数内 mutable map，
    // 否则 corelib 被网络线程调用时就是一个数据竞争。
    static const QHash<QChar, int> map = [] {
        QHash<QChar, int> m;
        m[QLatin1Char(SEATSHANGWU)] = ESPECIALSEATCOL;
        m[QLatin1Char(SEATTEDENG)] = ESPECIALSEATCOL;
        m[QLatin1Char(SEATYXYIDENG)] = EPRIFIRSTPRISEATCOL;
        m[QLatin1Char(SEATYIDENG)] = EFIRSTPRISEATCOL;
        m[QLatin1Char(SEATERDENG)] = ESECONDPRISEATCOL;
        m[QLatin1Char(SEATGAOJIDONGWUO)] = EADVSOFTCROUCHCOL;
        m[QLatin1Char(SEATRUANWUO)] = ESOFTCROUCHCOL;
        m[QLatin1Char(SEATDONGWUO)] = EADVSOFTCROUCHCOL;
        m[QLatin1Char(SEATYIDENGWUO)] = ESOFTCROUCHCOL;
        m[QLatin1Char(SEATERDEWUO)] = EHARDCROUCHCOL;
        m[QLatin1Char(SEATYINGWUO)] = EHARDCROUCHCOL;
        m[QLatin1Char(SEATRRUANZUO)] = ESOFTSEATCOL;
        m[QLatin1Char(SEATYINGZUO)] = EHARDSEATCOL;
        return m;
    }();
    return map.value(code, 0);
}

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

TrainSeatCell *lastCellForColumn(TrainRow &row, int column)
{
    for (int i = row.seats.size() - 1; i >= 0; --i) {
        if (row.seats.at(i).column == column) {
            return &row.seats[i];
        }
    }
    return nullptr;
}

TrainSeatCell *ensureCellForColumn(TrainRow &row, int column)
{
    if (TrainSeatCell *cell = lastCellForColumn(row, column)) {
        return cell;
    }
    TrainSeatCell cell;
    cell.column = column;
    row.seats.append(cell);
    return &row.seats.last();
}

// 跨天天数：到达时刻 = 出发时刻 + 历时，跨过一个 24 点就算一天。
int spendDaysOf(const QStringList &trainInfo)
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

void buildSeatCells(TrainRow &row, const QStringList &trainInfo)
{
    const QString secret = trainInfo[ESECRETSTR];
    const bool candidateTrain = trainInfo[ECANDIDATETRAINFLAG] == _("1");
    const QString candidateLimit = trainInfo[ECANDIDATESEATLIMIT];

    for (const auto &seatTypeData : seatColumns()) {
        const int column = seatTypeData.first;
        const TrainInfoEnum field = seatTypeData.second;

        // 原件这里写的是 if (列号 == ESWZNUM)，列号与字段号永远不相等，
        // 因此"商务座为空就跳过"的分支从未生效——这一列始终会写入（空值显示 "--"）。
        // 重构保持现有显示行为，不顺手改变表格长相。
        const QString raw = trainInfo[field];
        QString text = raw.isEmpty() ? _("--") : raw;
        bool canCandidate = false;

        if (!secret.isEmpty() && candidateTrain && text == _("无")
            && field != EWZNUM && field != EQTNUM) {
            text = _("候补");
            const QChar code = seatTypeNoToCode(field);
            if (code != QLatin1Char('0') && !candidateLimit.contains(code)) {
                canCandidate = true;
            }
        }

        TrainSeatCell cell;
        cell.column = column;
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
        const int column = priceColumn(code);

        if (column != 0) {
            TrainSeatCell *cell = ensureCellForColumn(row, column);
            cell->hasPrice = true;
            cell->price = price;
            cell->showPrice = showPrice;
        } else if (remaining < 3000) {
            TrainSeatCell *cell = ensureCellForColumn(row, EOTHERCOL);
            cell->hasPrice = true;
            cell->price = price;
            cell->showPrice = showPrice;
        }

        if (remaining >= 3000) {
            TrainSeatCell *cell = ensureCellForColumn(row, ENOSEATCOL);
            cell->hasPrice = true;
            cell->price = price;
            cell->showPrice = showPrice;
        }
    }
}

QString remarkOf(const QStringList &trainInfo)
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

TrainRow rowFromTrain(const QStringList &trainInfo, const QVariantMap &stationMap,
                      const TrainFilter &filter)
{
    TrainRow row;
    row.trainCode = trainInfo[ESTATIONTRAINCODE].isEmpty() ? _("--")
                                                           : trainInfo[ESTATIONTRAINCODE];
    row.trainNo = trainInfo[ETRAINNO];
    row.fromStationCode = trainInfo[EFROMSTATIONTELECODE];
    row.toStationCode = trainInfo[ETOSTATIONTELECODE];
    row.fromStationName = stationMap.value(row.fromStationCode).toString();
    row.toStationName = stationMap.value(row.toStationCode).toString();
    row.fromIsStart = row.fromStationCode == trainInfo[ESTARTSTATIONTELECODE];
    row.toIsEnd = row.toStationCode == trainInfo[EENDSTATIONTELECODE];
    row.startTime = trainInfo[ESTARTTIME];
    row.arriveTime = trainInfo[EARRIVETIME];
    row.duration = trainInfo[ESPENDTIME];
    row.remark = remarkOf(trainInfo);
    row.spendDays = filter.computeExtras() ? spendDaysOf(trainInfo) : -1;
    const QStringList typeFlags = trainInfo[EDWFLAG].split('#');
    row.fuxing = typeFlags.size() > 1 && typeFlags.at(1) == _("1");
    row.zineng = !typeFlags.isEmpty() && typeFlags.first() == _("5");
    row.donggan = typeFlags.size() > 5 && typeFlags.at(5) == _("D");
    row.listable = filter.computeExtras();

    buildSeatCells(row, trainInfo);
    if (filter.computeExtras()) {
        applyPrices(row, trainInfo[EYPINFONEW], filter.showPrice);
    }
    return row;
}

} // namespace

TrainRowResult TrainRowBuilder::build(const QVector<QStringList> &trains,
                                      const QVariantMap &stationMap,
                                      const TrainFilter &filter)
{
    TrainRowResult result;
    result.totalCount = trains.size();
    result.shownCount = trains.size();

    for (const QStringList &trainInfo : trains) {
        // 字段不全的响应直接跳过，宁可少一行也不读越界。
        if (trainInfo.size() < ETRAININFOMAX) {
            continue;
        }

        const QStringList typeFlags = trainInfo[EDWFLAG].split('#');
        const bool isFunXing = typeFlags.size() > 1 && typeFlags.at(1) == _("1");
        const bool isZiNeng = !typeFlags.isEmpty() && typeFlags.first() == _("5");
        const bool isDongGan = typeFlags.size() > 5 && typeFlags.at(5) == _("D");

        // 车次类型过滤：先看"复兴/智能/动感"三个开关，再看车次字头，最后看"其他"。
        // 字头到分组键的映射集中在 core::trainFilterKey（新版车次编排新增 X/S/N/V/Y）。
        const QChar prefixChar = trainInfo[ESTATIONTRAINCODE].isEmpty()
                                     ? QChar()
                                     : core::trainFilterKey(trainInfo[ESTATIONTRAINCODE].at(0));
        const int prefix = prefixChar.isNull() ? 0 : prefixChar.toLatin1();
        const bool matchedSpecial = (filter.typeShown('5') && isZiNeng)
                                    || (filter.typeShown('1') && isFunXing)
                                    || (filter.typeShown('d') && isDongGan);
        if (!matchedSpecial && !filter.typeShown(prefix) && !filter.typeShown('O')) {
            --result.shownCount;
            continue;
        }

        // 出发时间过滤，[startHour, endHour)。
        if (filter.startHour != 0 || filter.endHour != 24) {
            const QStringList timeParts = trainInfo[ESTARTTIME].split(':');
            if (!timeParts.isEmpty()) {
                const int hour = timeParts.at(0).toInt();
                if (hour < filter.startHour || hour >= filter.endHour) {
                    --result.shownCount;
                    continue;
                }
            }
        }

        if (!filter.grabMode && trainInfo[ECANWEBBUY] == _("Y")) {
            ++result.bookableCount;
        }

        // 运行图调整的车次不能订，单独收集，排在表格末尾。
        if (trainInfo[ECONTROLLEDTRAINFLAG] == _("1")
            || trainInfo[ECONTROLLEDTRAINFLAG] == _("2")) {
            TrainRow row;
            row.trainCode = trainInfo[ESTATIONTRAINCODE].isEmpty()
                                ? _("--")
                                : trainInfo[ESTATIONTRAINCODE];
            row.fromStationName = stationMap.value(trainInfo[EFROMSTATIONTELECODE]).toString();
            row.toStationName = stationMap.value(trainInfo[ETOSTATIONTELECODE]).toString();
            row.remark = trainInfo[ETEXTINFO];
            row.remarkShowsButton = false;
            row.invalid = true;
            result.invalidRows.append(row);
            continue;
        }

        result.rows.append(rowFromTrain(trainInfo, stationMap, filter));
    }

    return result;
}

} // namespace core
