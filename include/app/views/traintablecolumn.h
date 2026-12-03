#ifndef APP_VIEWS_TRAIN_TABLE_COLUMN_H
#define APP_VIEWS_TRAIN_TABLE_COLUMN_H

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
    EREMARKCOL,
    ETRAINTABLECOLUMNENDTOTAL
};

// 领域档位 → 表格列。档位与列一一对应，未知档位落在"其他"列。
int columnOfPriceBucket(core::PriceBucket bucket);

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
