#ifndef CORE_DOMAIN_SEAT_TYPE_CATALOG_H
#define CORE_DOMAIN_SEAT_TYPE_CATALOG_H

#include <QChar>
#include <QPair>
#include <QString>
#include <QVector>

#include "core/domain/train_fields.h"

namespace core {

// 一种席别在四套映射里的全部身份：
//   * field       车次信息表里的余票字段（`|` 分隔的第几列）；
//   * ticketIndex 余票矩阵/已选席别数组里的列号（历史上 = field - EGGNUM）；
//   * name        中文显示名；
//   * submitCode  提交订单时的席别代码（passengerTicketStr 里的那个字母）；
//   * priceCode   票价串 yp_info 里的席别字母；
//   * tableColumn 车次表格里的列。
//
// 这四件事原先散在 seat_codes.h（提交码宏）、analysis.cpp（五张 QMap）、
// train_row.cpp（票价字母→列、列→字段）里，同一个概念有多个真值来源：
// 比如「无座」同时有 'O'(SEATWUZUO 宏，其实是二等座)、'W'、'WZ' 三种写法，
// 「高级软卧」的提交码在 analysis 里是 '6'、在 seat_codes.h 里却是 'A'（高级动卧）。
// 现在只有这一张表，其余映射都由它派生。
struct SeatTypeInfo
{
    TrainInfoEnum field;
    const char *key;  // 稳定英文标识，仅用于日志/测试，不参与协议
    QString name;
    QChar submitCode;
    QChar priceCode;  // 票价格里出现的字母；0 表示票价格里不会出现
    int tableColumn;
    int displayRank;  // 表格里占一列的席别按它排序；< 0 表示不单独占列
};

class SeatTypeCatalog
{
public:
    static const QVector<SeatTypeInfo> &all();

    static const SeatTypeInfo *byField(int fieldIndex);
    static const SeatTypeInfo *byName(const QString &name);
    static const SeatTypeInfo *bySubmitCode(QChar code);
    static const SeatTypeInfo *byPriceCode(QChar code);
    static const SeatTypeInfo *byTicketIndex(int ticketIndex);

    // 余票矩阵的列数（= 席别字段的个数，包含没有显示名的保留位）。
    static constexpr int kTicketColumns = int(EYPEX) - int(EGGNUM);
    static int ticketColumnCount();
    // 字段 → 余票矩阵列号；非法字段返回 -1（不再是裸的 field - EGGNUM）。
    static int ticketIndex(int fieldIndex);

    static QString nameOfField(int fieldIndex);
    static QString nameOfTicketIndex(int ticketIndex);
    static QString nameOfSubmitCode(QChar code);
    static QChar submitCodeOfField(int fieldIndex);
    static QChar submitCodeOfName(const QString &name);
    // 票价字母 → 表格列；未登记返回 0，调用方按“其他”处理（保持原有取值语义）。
    static int tableColumnOfPriceCode(QChar code);

    // 表格里实际占列的席别（按 displayRank 排序），元素为 (列号, 字段)。
    // 与旧的 train_row 内建表逐项一致：特等座/商务座同列，动卧不单独占列。
    static const QVector<QPair<int, TrainInfoEnum>> &displayColumns();
};

}  // namespace core

#endif // CORE_DOMAIN_SEAT_TYPE_CATALOG_H
