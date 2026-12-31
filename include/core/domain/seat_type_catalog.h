#ifndef CORE_DOMAIN_SEAT_TYPE_CATALOG_H
#define CORE_DOMAIN_SEAT_TYPE_CATALOG_H

#include <QChar>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

#include "core/domain/price_bucket.h"
#include "core/domain/train_fields.h"

namespace core {

// 一种席别在四套映射里的全部身份：
//   * field       车次信息表里的余票字段（`|` 分隔的第几列）；
//   * ticketIndex 余票矩阵/已选席别数组里的列号（历史上 = field - EGGNUM）；
//   * name        中文显示名；
//   * submitCode  提交订单时的席别代码（passengerTicketStr 里的那个字母）；
//   * priceCode   票价串 yp_info 里的席别字母；
//   * bucket      价格档位——余票与票价最终落在哪一档（core::PriceBucket）。
//
// 这几件事原先散在 seat_codes.h（提交码宏）、analysis.cpp（五张 QMap）、
// train_row.cpp（票价字母→列、列→字段）里，同一个概念有多个真值来源：
// 比如「无座」同时有 'O'(SEATWUZUO 宏，其实是二等座)、'W'、'WZ' 三种写法，
// 「高级软卧」的提交码在 analysis 里是 '6'、在 seat_codes.h 里却是 'A'（高级动卧）。
// 现在只有这一张表，其余映射都由它派生。
//
// 三个次序也在这张表里，因为它们同样是"关于席别的事实"：
//   * displayRank 表格里占一列的席别按它排序（< 0 表示不单独占列）；
//   * selectRank  席别选择对话框里的次序（< 0 表示不列入选择）——
//     这个次序就是提交优先级，改动它等于改提交策略；
//   * priceRank   价格由低到高的次序（< 0 表示不参与价格排序，如「其他」）。
//
// 注意 bucket 是领域档位，不是表格列号：core 不知道表格怎么排，
// 表格列由 app/views/traintablecolumn.h 把 bucket 翻译成列。
struct SeatTypeInfo
{
    TrainInfoEnum field;
    const char *key;  // 稳定英文标识，仅用于日志/测试，不参与协议
    QString name;
    QChar submitCode;
    QChar priceCode;  // 票价格里出现的字母；0 表示票价格里不会出现
    core::PriceBucket bucket;
    int displayRank;  // 表格里占一列的席别按它排序；< 0 表示不单独占列
    int selectRank;   // 选择对话框里的次序；< 0 表示不列入选择
    int priceRank;    // 价格由低到高的次序；< 0 表示不参与价格排序
};

class SeatTypeCatalog
{
public:
    static const QVector<SeatTypeInfo> &all();

    // 五个查询都走一次性构建的索引：字段/矩阵列是定长数组按下标直取，
    // 名字/提交码/票价字母是预建 QHash。单次调用不扫描事实表，平均 O(1)。
    // 事实表只在构建索引时遍历一次；重复查询不会随席别数量增长。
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
    // 席别名 → 余票矩阵列号；未登记返回空（调用方按"跳过该席别"处理）。
    static std::optional<int> ticketIndexOfName(const QString &name);
    // 一批席别名 → 余票矩阵列号；未登记的直接跳过，不会把后面的席别顶错位。
    static QVector<int> ticketIndexesOfNames(const QList<QString> &names);
    // 余票矩阵列号 → 提交码；该列没有登记席别时返回 unsupportedCode()。
    static QChar submitCodeOfTicketIndex(int ticketIndex);
    // 席别表里没有的占位码，不是真实席别；"提交码不支持"只在这里定义一次。
    static QChar unsupportedCode() { return QChar('0'); }
    // 卧铺席别提交码（选铺要按人数计数）：从席别表的卧铺档位派生，
    // 另收协议里没有独立票价列的一等卧 'I' / 二等卧 'J'。
    static bool isBerthSubmitCode(QChar code);
    // 支持在线选座的席别提交码（按 selectRank 排序）：一等/二等/特等/商务/优选一等。
    // 由席别表派生，界面不再自己抄一份 'M'/'O'/'P'/'9'/'D'。
    static QVector<QChar> reservableSubmitCodes();
    // 学生优惠票可选席别（《国铁集团客规》第十六条、铁客运价格规则第二十四条）：
    //   普速：硬座、硬卧（卧铺部分全价）、无座（随硬座/二等座席别发售）；
    //   动车组：二等座、一等座、动车组卧铺各席别（本表只登记了“动卧”）。
    // 不适用：商务座、特等座、优选一等座、软座、软卧、高级软卧。
    // 注意 initDc 的 ticket_seat_codeMap['3'] 是按车次能力生成的：G/D 车只有
    // 一等座/二等座，普速车还含硬座/硬卧，不能把那一次回包当成全局名单。
    static bool isStudentTicketSeatName(const QString &name);
    static bool isStudentTicketSubmitCode(QChar code);
    // 学生票模式下界面与算法共用的可选席别名单（按 selectRank 排序）。
    static QStringList studentTicketSelectableSeatNames();
    // 票价字母 → 价格档位；未登记返回空（调用方按"其他"处理）。
    static std::optional<core::PriceBucket> bucketOfPriceCode(QChar code);

    // 表格里实际占列的席别（按 displayRank 排序），元素为 (档位, 字段)。
    // 与旧的 train_row 内建表逐项一致：特等座/商务座同档，动卧不单独占列。
    static const QVector<QPair<core::PriceBucket, TrainInfoEnum>> &displayBuckets();

    // 席别选择对话框里的名单（按 selectRank 排序）。
    //
    // 以前这个名单硬编码在 app/views/dialogs/seattypedialog.cpp 里，与本表
    // 各写一份：它漏了「软座」——软座在表格和算法里都支持，用户却在界面上
    // 勾不到。名单必须从这张表派生，否则漂移会再次发生。
    static QStringList selectableSeatNames();

    // 登记了显示名的席别字段（余票矩阵要读的列），按字段顺序返回。
    //
    // 注意 EYBNUM 不在其中：那一列在车次信息表里没有界面/协议含义，历史实现
    // 也一直没有读它，余票矩阵的该列保持 0。改动这里会改变候补判定
    // （0 = 售罄可候补，-1 = 未知不可候补）。
    static const QVector<int> &namedFields();

    // 价格由低到高 / 由高到低的余票矩阵列号。
    //
    // 价格顺序过去在 analysis.cpp 里抄了三份（两份便宜优先、一份贵优先），
    // 其中贵优先那份恰好是便宜优先的逆序。三份都从这里的 priceRank 派生。
    static QVector<int> priceOrderIndexes();
    static QVector<int> expensiveOrderIndexes();
};

}  // namespace core

#endif // CORE_DOMAIN_SEAT_TYPE_CATALOG_H
