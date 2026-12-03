#include "core/domain/seat_type_catalog.h"

#include <algorithm>

namespace core {

namespace {

// 唯一的事实表。顺序无关（查询都走查找），但请保持字段分组可读。
const QVector<SeatTypeInfo> &table()
{
    static const QVector<SeatTypeInfo> rows = {
        // field, key, name, submitCode, priceCode, bucket, displayRank
        {ESWZNUM, "business", QStringLiteral("商务座"), QChar('9'), QChar('9'),
         core::PriceBucket::SpecialSeat, 1},
        {ETZNUM, "special", QStringLiteral("特等座"), QChar('P'), QChar('P'),
         core::PriceBucket::SpecialSeat, 0},
        {EGGNUM, "premium_first", QStringLiteral("优选一等座"), QChar('D'), QChar('D'),
         core::PriceBucket::PremiumFirst, 2},
        {EZYNUM, "first", QStringLiteral("一等座"), QChar('M'), QChar('M'),
         core::PriceBucket::First, 3},
        {EZENUM, "second", QStringLiteral("二等座"), QChar('O'), QChar('O'),
         core::PriceBucket::Second, 4},
        {EGRNUM, "deluxe_soft_sleeper", QStringLiteral("高级软卧"), QChar('6'), QChar('6'),
         core::PriceBucket::DeluxeSoftSleeper, 5},
        {ERWNUM, "soft_sleeper", QStringLiteral("软卧"), QChar('4'), QChar('4'),
         core::PriceBucket::SoftSleeper, 6},
        {EYWNUM, "hard_sleeper", QStringLiteral("硬卧"), QChar('3'), QChar('3'),
         core::PriceBucket::HardSleeper, 7},
        {ERZNUM, "soft_seat", QStringLiteral("软座"), QChar('2'), QChar('2'),
         core::PriceBucket::SoftSeat, 8},
        {EYZNUM, "hard_seat", QStringLiteral("硬座"), QChar('1'), QChar('1'),
         core::PriceBucket::HardSeat, 9},
        {EWZNUM, "no_seat", QStringLiteral("无座"), QChar('W'), QChar('W'),
         core::PriceBucket::NoSeat, 10},
        {EQTNUM, "other", QStringLiteral("其他"), QChar('H'), QChar('H'),
         core::PriceBucket::Other, 11},
        // 动卧没有独立列：票价落在“高级软卧”档，余票也不单独显示，
        // 但提交订单时必须用 'F'，所以它必须留在表里。
        {ESRRBNUM, "sleeper", QStringLiteral("动卧"), QChar('F'), QChar('F'),
         core::PriceBucket::DeluxeSoftSleeper, -1},
        // 车次信息表里 EYBNUM 这一列没有任何界面/协议含义，保留占位以免
        // 余票矩阵的列号整体平移。
        {EYBNUM, "reserved_yb", QString(), QChar(0), QChar(0),
         core::PriceBucket::DeluxeSoftSleeper, -1},
    };
    return rows;
}

}  // namespace

const QVector<SeatTypeInfo> &SeatTypeCatalog::all()
{
    return table();
}

const SeatTypeInfo *SeatTypeCatalog::byField(int fieldIndex)
{
    for (const SeatTypeInfo &row : table()) {
        if (int(row.field) == fieldIndex) {
            return &row;
        }
    }
    return nullptr;
}

const SeatTypeInfo *SeatTypeCatalog::byName(const QString &name)
{
    if (name.isEmpty()) {
        return nullptr;
    }
    for (const SeatTypeInfo &row : table()) {
        if (row.name == name) {
            return &row;
        }
    }
    return nullptr;
}

const SeatTypeInfo *SeatTypeCatalog::bySubmitCode(QChar code)
{
    if (code.isNull()) {
        return nullptr;
    }
    for (const SeatTypeInfo &row : table()) {
        if (row.submitCode == code) {
            return &row;
        }
    }
    return nullptr;
}

const SeatTypeInfo *SeatTypeCatalog::byPriceCode(QChar code)
{
    if (code.isNull()) {
        return nullptr;
    }
    for (const SeatTypeInfo &row : table()) {
        if (row.priceCode == code) {
            return &row;
        }
    }
    return nullptr;
}

const SeatTypeInfo *SeatTypeCatalog::byTicketIndex(int ticketIndex)
{
    if (ticketIndex < 0 || ticketIndex >= ticketColumnCount()) {
        return nullptr;
    }
    for (const SeatTypeInfo &row : table()) {
        if (int(row.field) - int(EGGNUM) == ticketIndex) {
            return &row;
        }
    }
    return nullptr;
}

int SeatTypeCatalog::ticketColumnCount()
{
    return kTicketColumns;
}

int SeatTypeCatalog::ticketIndex(int fieldIndex)
{
    if (fieldIndex < int(EGGNUM) || fieldIndex >= int(EYPEX)) {
        return -1;
    }
    return fieldIndex - int(EGGNUM);
}

QString SeatTypeCatalog::nameOfField(int fieldIndex)
{
    const SeatTypeInfo *row = byField(fieldIndex);
    return row && !row->name.isEmpty() ? row->name : QStringLiteral("未知");
}

QString SeatTypeCatalog::nameOfTicketIndex(int ticketIndex)
{
    const SeatTypeInfo *row = byTicketIndex(ticketIndex);
    return row && !row->name.isEmpty() ? row->name : QStringLiteral("未知");
}

QString SeatTypeCatalog::nameOfSubmitCode(QChar code)
{
    const SeatTypeInfo *row = bySubmitCode(code);
    return row && !row->name.isEmpty() ? row->name : QStringLiteral("未知");
}

QChar SeatTypeCatalog::submitCodeOfField(int fieldIndex)
{
    const SeatTypeInfo *row = byField(fieldIndex);
    return row ? row->submitCode : QChar('0');
}

QChar SeatTypeCatalog::submitCodeOfName(const QString &name)
{
    const SeatTypeInfo *row = byName(name);
    return row ? row->submitCode : QChar('0');
}

std::optional<int> SeatTypeCatalog::ticketIndexOfName(const QString &name)
{
    const SeatTypeInfo *row = byName(name);
    if (!row) {
        return std::nullopt;
    }
    return ticketIndex(int(row->field));
}

QVector<int> SeatTypeCatalog::ticketIndexesOfNames(const QList<QString> &names)
{
    QVector<int> indexes;
    indexes.reserve(names.size());
    for (const QString &name : names) {
        if (std::optional<int> index = ticketIndexOfName(name)) {
            indexes.append(*index);
        }
    }
    return indexes;
}

QChar SeatTypeCatalog::submitCodeOfTicketIndex(int ticketIndex)
{
    const SeatTypeInfo *row = byTicketIndex(ticketIndex);
    return row ? row->submitCode : QChar('0');
}

std::optional<core::PriceBucket> SeatTypeCatalog::bucketOfPriceCode(QChar code)
{
    if (const SeatTypeInfo *row = byPriceCode(code)) {
        return row->bucket;
    }
    // 票价串里还会出现没有独立余票字段的卧铺代码（高级动卧/一等卧/二等卧），
    // 它们只影响票价落在哪一档，所以留在这里而不是塞进席别表。
    switch (code.unicode()) {
    case 'A':  // 高级动卧
        return core::PriceBucket::DeluxeSoftSleeper;
    case 'I':  // 一等卧
        return core::PriceBucket::SoftSleeper;
    case 'J':  // 二等卧
        return core::PriceBucket::HardSleeper;
    default:
        return std::nullopt;
    }
}

const QVector<QPair<core::PriceBucket, TrainInfoEnum>> &SeatTypeCatalog::displayBuckets()
{
    static const QVector<QPair<core::PriceBucket, TrainInfoEnum>> columns = [] {
        QVector<QPair<int, SeatTypeInfo>> ranked;
        for (const SeatTypeInfo &row : table()) {
            if (row.displayRank >= 0) {
                ranked.append({row.displayRank, row});
            }
        }
        std::sort(ranked.begin(), ranked.end(),
                  [](const QPair<int, SeatTypeInfo> &lhs, const QPair<int, SeatTypeInfo> &rhs) {
                      return lhs.first < rhs.first;
                  });
        QVector<QPair<core::PriceBucket, TrainInfoEnum>> result;
        result.reserve(ranked.size());
        for (const QPair<int, SeatTypeInfo> &item : ranked) {
            result.append({item.second.bucket, item.second.field});
        }
        return result;
    }();
    return columns;
}

}  // namespace core
