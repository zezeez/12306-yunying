#include "core/domain/seat_type_catalog.h"

#include <algorithm>
#include <QHash>

namespace core {

namespace {

// 唯一的事实表。顺序无关（查询都走查找），但请保持字段分组可读。
//
// 末尾三列是三种次序（表格列序、选择对话框次序、价格次序）：
//   * displayRank —— 表格里占一列的席别按它排序；
//   * selectRank  —— 选择对话框里的次序，也就是提交优先级；
//   * priceRank   —— 价格由低到高。
// 三份名单（席别选择、余票字段、价格顺序）都从这里派生，不再各写一份。
const QVector<SeatTypeInfo> &table()
{
    static const QVector<SeatTypeInfo> rows = {
        // field, key, name, submitCode, priceCode, bucket, displayRank, selectRank, priceRank
        {ESWZNUM, "business", QStringLiteral("商务座"), QChar('9'), QChar('9'),
         core::PriceBucket::SpecialSeat, 1, 3, 8},
        {ETZNUM, "special", QStringLiteral("特等座"), QChar('P'), QChar('P'),
         core::PriceBucket::SpecialSeat, 0, 4, 7},
        {EGGNUM, "premium_first", QStringLiteral("优选一等座"), QChar('D'), QChar('D'),
         core::PriceBucket::PremiumFirst, 2, 0, 4},
        {EZYNUM, "first", QStringLiteral("一等座"), QChar('M'), QChar('M'),
         core::PriceBucket::First, 3, 1, 3},
        {EZENUM, "second", QStringLiteral("二等座"), QChar('O'), QChar('O'),
         core::PriceBucket::Second, 4, 2, 2},
        {EGRNUM, "deluxe_soft_sleeper", QStringLiteral("高级软卧"), QChar('6'), QChar('6'),
         core::PriceBucket::DeluxeSoftSleeper, 5, 5, 10},
        // 动卧票价码 'F' 与软卧 '4'、一等卧 'I' 同属「软卧/动卧」一列（GR_ 才是
        // 高级软卧列，收 '6' 与高级动卧 'A'）。12306 查票页 JS 的 seat_types 映射
        // 即如此；把 'F' 归到 DeluxeSoftSleeper 会让 D 字头动卧票价跑到高级软卧列。
        {ERWNUM, "soft_sleeper", QStringLiteral("软卧"), QChar('4'), QChar('4'),
         core::PriceBucket::SoftSleeper, 6, 6, 9},
        {EYWNUM, "hard_sleeper", QStringLiteral("硬卧"), QChar('3'), QChar('3'),
         core::PriceBucket::HardSleeper, 7, 8, 6},
        {ERZNUM, "soft_seat", QStringLiteral("软座"), QChar('2'), QChar('2'),
         core::PriceBucket::SoftSeat, 8, 9, 5},
        {EYZNUM, "hard_seat", QStringLiteral("硬座"), QChar('1'), QChar('1'),
         core::PriceBucket::HardSeat, 9, 10, 1},
        {EWZNUM, "no_seat", QStringLiteral("无座"), QChar('W'), QChar('W'),
         core::PriceBucket::NoSeat, 10, 11, 0},
        {EQTNUM, "other", QStringLiteral("其他"), QChar('H'), QChar('H'),
         core::PriceBucket::Other, 11, 12, -1},
        // 动卧没有独立列：票价落在“软卧/动卧”档（与 '4'/'I' 同列），余票也不
        // 单独显示，但提交订单时必须用 'F'，所以它必须留在表里。
        {ESRRBNUM, "sleeper", QStringLiteral("动卧"), QChar('F'), QChar('F'),
         core::PriceBucket::SoftSleeper, -1, 7, 11},
        // 车次信息表里 EYBNUM 这一列没有任何界面/协议含义，保留占位以免
        // 余票矩阵的列号整体平移。
        {EYBNUM, "reserved_yb", QString(), QChar(0), QChar(0),
         core::PriceBucket::DeluxeSoftSleeper, -1, -1, -1},
    };
    return rows;
}

// 按某一列次序排好的行（次序 < 0 的行不参与）。
QVector<SeatTypeInfo> rankedBy(int SeatTypeInfo::*rank)
{
    QVector<QPair<int, SeatTypeInfo>> ranked;
    for (const SeatTypeInfo &row : table()) {
        const int value = row.*rank;
        if (value >= 0) {
            ranked.append({value, row});
        }
    }
    std::sort(ranked.begin(), ranked.end(),
              [](const QPair<int, SeatTypeInfo> &lhs, const QPair<int, SeatTypeInfo> &rhs) {
                  return lhs.first < rhs.first;
              });
    QVector<SeatTypeInfo> result;
    result.reserve(ranked.size());
    for (const QPair<int, SeatTypeInfo> &item : ranked) {
        result.append(item.second);
    }
    return result;
}

// 唯一一次遍历事实表，把五种身份预建成索引。此后所有查询都只做一次
// 下标访问或哈希查找；指针指向 table() 里的静态行，生命周期与进程相同。
//
// 哈希键冲突时保留表中先出现的行：旧的线性查找也是"命中第一行即返回"，
// 这里不能因为换了容器就改变既有语义。
struct SeatLookup
{
    QVector<const SeatTypeInfo *> byFieldIndex;
    QHash<QString, const SeatTypeInfo *> byNameIndex;
    QHash<QChar, const SeatTypeInfo *> bySubmitCodeIndex;
    QHash<QChar, const SeatTypeInfo *> byPriceCodeIndex;

    SeatLookup()
        : byFieldIndex(SeatTypeCatalog::kTicketColumns,
                       static_cast<const SeatTypeInfo *>(nullptr))
    {
        const int columns = int(byFieldIndex.size());
        for (const SeatTypeInfo &row : table()) {
            const int index = int(row.field) - int(EGGNUM);
            if (index >= 0 && index < columns) {
                byFieldIndex[index] = &row;
            }
            if (!row.name.isEmpty() && !byNameIndex.contains(row.name)) {
                byNameIndex.insert(row.name, &row);
            }
            if (!row.submitCode.isNull() && !bySubmitCodeIndex.contains(row.submitCode)) {
                bySubmitCodeIndex.insert(row.submitCode, &row);
            }
            if (!row.priceCode.isNull() && !byPriceCodeIndex.contains(row.priceCode)) {
                byPriceCodeIndex.insert(row.priceCode, &row);
            }
        }
    }
};

const SeatLookup &lookup()
{
    static const SeatLookup index;
    return index;
}

}  // namespace

const QVector<SeatTypeInfo> &SeatTypeCatalog::all()
{
    return table();
}

const SeatTypeInfo *SeatTypeCatalog::byField(int fieldIndex)
{
    const int index = ticketIndex(fieldIndex);
    if (index < 0) {
        return nullptr;
    }
    return lookup().byFieldIndex[index];
}

const SeatTypeInfo *SeatTypeCatalog::byName(const QString &name)
{
    if (name.isEmpty()) {
        return nullptr;
    }
    return lookup().byNameIndex.value(name, nullptr);
}

const SeatTypeInfo *SeatTypeCatalog::bySubmitCode(QChar code)
{
    if (code.isNull()) {
        return nullptr;
    }
    return lookup().bySubmitCodeIndex.value(code, nullptr);
}

const SeatTypeInfo *SeatTypeCatalog::byPriceCode(QChar code)
{
    if (code.isNull()) {
        return nullptr;
    }
    return lookup().byPriceCodeIndex.value(code, nullptr);
}

const SeatTypeInfo *SeatTypeCatalog::byTicketIndex(int ticketIndex)
{
    if (ticketIndex < 0 || ticketIndex >= ticketColumnCount()) {
        return nullptr;
    }
    return lookup().byFieldIndex[ticketIndex];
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
    return row ? row->submitCode : unsupportedCode();
}

QChar SeatTypeCatalog::submitCodeOfName(const QString &name)
{
    const SeatTypeInfo *row = byName(name);
    return row ? row->submitCode : unsupportedCode();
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
    return row ? row->submitCode : unsupportedCode();
}

bool SeatTypeCatalog::isBerthSubmitCode(QChar code)
{
    // 一等卧/二等卧在票价表里与软卧、硬卧共列，没有独立 SeatTypeInfo 行，
    // 但提交订单时必须当卧铺参与选铺计数。
    constexpr char kFirstClassBerth = 'I';
    constexpr char kSecondClassBerth = 'J';
    if (code == QChar(kFirstClassBerth) || code == QChar(kSecondClassBerth)) {
        return true;
    }
    const SeatTypeInfo *row = bySubmitCode(code);
    return row && (row->bucket == core::PriceBucket::DeluxeSoftSleeper
                   || row->bucket == core::PriceBucket::SoftSleeper
                   || row->bucket == core::PriceBucket::HardSleeper);
}

QVector<QChar> SeatTypeCatalog::reservableSubmitCodes()
{
    QVector<QChar> result;
    for (const SeatTypeInfo &row : rankedBy(&SeatTypeInfo::selectRank)) {
        switch (row.bucket) {
        case core::PriceBucket::SpecialSeat:
        case core::PriceBucket::PremiumFirst:
        case core::PriceBucket::First:
        case core::PriceBucket::Second:
            result.append(row.submitCode);
            break;
        default:
            break;
        }
    }
    return result;
}

bool SeatTypeCatalog::isStudentTicketSeatName(const QString &name)
{
    // 学生优惠票席别规则（客规第十六条 / 铁路客运价格规则第二十四条）：
    //   普速：硬座、硬卧（使用卧铺另收全价卧铺票价）、无座；
    //   动车组：二等座、一等座、动车组卧铺各席别（本表对应“动卧”）。
    // 商务座、特等座、优选一等座、软座、软卧、高级软卧不发售学生优惠票。
    //
    // initDc 的 ticket_seat_codeMap['3'] 是按车次实际能力生成的：动车组车
    // 只见一等座/二等座，普速车还包含硬座/硬卧，不能把某次动车组回包当全局。
    static const QStringList allowed = {
        QStringLiteral("硬座"), QStringLiteral("硬卧"), QStringLiteral("无座"),
        QStringLiteral("一等座"), QStringLiteral("二等座"), QStringLiteral("动卧"),
    };
    return allowed.contains(name);
}

bool SeatTypeCatalog::isStudentTicketSubmitCode(QChar code)
{
    const SeatTypeInfo *row = bySubmitCode(code);
    return row && isStudentTicketSeatName(row->name);
}

QStringList SeatTypeCatalog::studentTicketSelectableSeatNames()
{
    static const QStringList names = [] {
        QStringList result;
        for (const QString &name : selectableSeatNames()) {
            if (isStudentTicketSeatName(name)) {
                result.append(name);
            }
        }
        return result;
    }();
    return names;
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
        QVector<QPair<core::PriceBucket, TrainInfoEnum>> result;
        const auto &ranked = rankedBy(&SeatTypeInfo::displayRank);
        for (const SeatTypeInfo &row : ranked) {
            result.append({row.bucket, row.field});
        }
        return result;
    }();
    return columns;
}

QStringList SeatTypeCatalog::selectableSeatNames()
{
    static const QStringList names = [] {
        QStringList result;
        const auto &ranked = rankedBy(&SeatTypeInfo::selectRank);
        for (const SeatTypeInfo &row : ranked) {
            result.append(row.name);
        }
        return result;
    }();
    return names;
}

const QVector<int> &SeatTypeCatalog::namedFields()
{
    static const QVector<int> fields = [] {
        QVector<int> result;
        for (const SeatTypeInfo &row : table()) {
            if (!row.name.isEmpty()) {
                result.append(int(row.field));
            }
        }
        return result;
    }();
    return fields;
}

QVector<int> SeatTypeCatalog::priceOrderIndexes()
{
    static const QVector<int> indexes = [] {
        QVector<int> result;
        const auto &ranked = rankedBy(&SeatTypeInfo::priceRank);
        for (const SeatTypeInfo &row : ranked) {
            result.append(ticketIndex(int(row.field)));
        }
        return result;
    }();
    return indexes;
}

QVector<int> SeatTypeCatalog::expensiveOrderIndexes()
{
    static const QVector<int> indexes = [] {
        QVector<int> result = priceOrderIndexes();
        // 价格高的优先，就是价格低的优先的逆序：两份顺序只从 priceRank 派生。
        std::reverse(result.begin(), result.end());
        return result;
    }();
    return indexes;
}

}  // namespace core
