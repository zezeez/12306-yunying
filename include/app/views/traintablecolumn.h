#ifndef APP_VIEWS_TRAIN_TABLE_COLUMN_H
#define APP_VIEWS_TRAIN_TABLE_COLUMN_H

#include <limits>

#include <QString>
#include <QVariant>

#include "core/domain/price_bucket.h"

// 车次表格的列布局：纯展示模型，core 不参与。
//
// core 的行数据只带"这一格是哪个价格档位"（core::PriceBucket），
// 由本表翻译成 model 的列号。core 因此不必知道"第几列"，
// 表格增删一列也不会牵动 core 的解析与选择逻辑。

enum TrainTableColumnEnum {
    ETRAINNOCOL = 0,
    EFROMSTATIONCOL,
    ETOSTATIONCOL,
    ESTARTTIMECOL,
    EARRIVETIMECOL,
    EUSEDTIMECOL,
    ESPECIALSEATCOL,
    EPRIFIRSTPRISEATCOL,
    EFIRSTPRISEATCOL,
    ESECONDPRISEATCOL,
    EADVSOFTCROUCHCOL,
    ESOFTCROUCHCOL,
    EHARDCROUCHCOL,
    ESOFTSEATCOL,
    EHARDSEATCOL,
    ENOSEATCOL,
    EOTHERCOL,
    // 精简模式下的一行式余票摘要：把常用席别压缩到一列，避免横向滚动才能比价。
    // 完整模式下隐藏，列序与模型索引保持不变。
    ESEATSUMMARYCOL,
    EREMARKCOL,
    ETRAINTABLECOLUMNENDTOTAL
};

// 领域档位 → 表格列。档位与列一一对应，未知档位落在"其他"列。
int columnOfPriceBucket(core::PriceBucket bucket);

// 数值排序键放在独立角色里：显示文本保持“08:00/4小时38分/有”，
// 排序时比较的是分钟数或余票数量，不能让 QStandardItem 按字符串比。
constexpr int ETRAINTABLESORTROLE = Qt::UserRole + 60;
// 余票摘要列在"余票/票价"两种展示模式下的数值排序键：
// 切换展示模式时据此更新 ETRAINTABLESORTROLE，再按当前表头箭头重排。
constexpr int ESEATSUMMARYAVAILSORTROLE = Qt::UserRole + 61;
constexpr int ESEATSUMMARYPRICESORTROLE = Qt::UserRole + 62;
// M17：票价摘要文本与余票摘要配色独立存角色，让 ToolTipRole 始终只放“当前显示的摘要”，
// 而 applyShowType() 切换余票/票价时仍有完整数据源与配色可切。
constexpr int ESEATSUMMARYPRICEROLE = Qt::UserRole + 63;
constexpr int ESEATSUMMARYAVAILBRUSHROLE = Qt::UserRole + 64;
// M41：席别票价/余票备份独立角色，不再借用 Qt::ToolTipRole / Qt::WhatsThisRole，
// 避免与单元格提示或无效行提示文本互相污染。
constexpr int ESEATPRICEBACKUPROLE = Qt::UserRole + 65;
constexpr int ESEATAVAILBACKUPROLE = Qt::UserRole + 66;
// P1-33/M41：运行图调整（暂停发售）无效行的排序键哨兵，升序排序一律置底；
// 无效行各席位列排序键都是它，applyShowType() 据此整行跳过。
constexpr qint64 kInvalidRowSortKey = std::numeric_limits<qint64>::max();
// "HH:mm" → 从 0 点起的分钟数；非法值返回 -1。
int trainClockSortKey(const QString &clock);
// 席别单元格文本 → 可比较的数值：有票 > 候补 > 无票 > "--"。
qint64 trainSeatSortKey(const QString &text);

// 表格单元格里用 Qt::UserRole 携带的车次类型位。
// 只有"其他"列写这些位：表头筛选和切换余票/票价都读这一列。
#define ISFUXING(x) (((x) & (1 << 0)) != 0)
#define ISZINENG(x) (((x) & (1 << 1)) != 0)
#define ISDONGGAN(x) (((x) & (1 << 2)) != 0)
#define CANCANDIDATE(x) (((x) & (1 << 3)) != 0)

#define SETFUXING(x, b) ((x) = (x) | ((b) << 0))
#define SETZINENG(x, b) ((x) = (x) | ((b) << 1))
#define SETDONGGAN(x, b) ((x) = (x) | ((b) << 2))
#define SETCANCANDIDATE(x, b) ((x) = (x) | ((b) << 3))

#endif // APP_VIEWS_TRAIN_TABLE_COLUMN_H
