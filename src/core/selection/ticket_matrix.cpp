#include "core/selection/ticket_matrix.h"

#include "core/domain/seat_type_catalog.h"
#include "core/domain/ticket_count.h"
#include "core/domain/train_description.h"

namespace core {
namespace analysis {

TicketMatrix buildTicketMatrix(const QVector<TrainRowFields> &trains)
{
    // 列数来自席别表；列号由 core::SeatTypeCatalog::ticketIndex() 统一换算，
    // 不再在本文件里按"枚举值 - EGGNUM"现算。
    constexpr int kTicketColumns = core::SeatTypeCatalog::kTicketColumns;

    // 一次分配：rows * columns 个 int 全部初始化为 kSoldOut。
    // 未登记显示名的列（如 EYBNUM）因此保持 0，与既有实现逐行初始化的语义一致。
    TicketMatrix matrix(trains.size(), kTicketColumns);
    const auto &fields = core::SeatTypeCatalog::namedFields();
    for (int i = 0; i < trains.size(); ++i) {
        const TrainRowFields &row = trains[i];
        for (int field : fields) {
            const QString &text = row[field];
            int value = core::TicketCount::kUnknown;
            if (text == QStringLiteral("有")) {
                value = core::TicketCount::kPlenty;
            } else if (!text.isEmpty() && text != QStringLiteral("无")
                       && text != QStringLiteral("*")) {
                value = text.toInt();
            } else if (!text.isEmpty() && text == QStringLiteral("无")) {
                value = core::TicketCount::kSoldOut;
            }
            matrix.set(i, core::SeatTypeCatalog::ticketIndex(field), value);
        }
    }
    return matrix;
}

int ticketCountOf(const TicketMatrix &matrix, int trainIndex, int column)
{
    return matrix.at(trainIndex, column);
}

int countTickets(const TicketMatrix &matrix, int trainIndex, const QVector<int> &columns)
{
    int total = 0;
    for (int column : columns) {
        const int count = ticketCountOf(matrix, trainIndex, column);
        // 售罄与无数据不贡献票数；“有”按 kPlenty 真实计入。
        if (core::TicketCount(count).hasTickets()) {
            total += count;
        }
    }
    return total;
}

core::TrainIdentifyKey trainLabelOf(const SelectionSnapshot &snapshot, int index)
{
    const TrainRowFields &row = snapshot.trains[index];
    return core::trainLabel(row[ESTATIONTRAINCODE],
                            snapshot.stationMap.value(row[EFROMSTATIONTELECODE]),
                            snapshot.stationMap.value(row[ETOSTATIONTELECODE]));
}

} // namespace analysis
} // namespace core
