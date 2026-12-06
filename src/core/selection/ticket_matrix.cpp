#include "core/selection/ticket_matrix.h"

#include "core/domain/seat_type_catalog.h"
#include "core/domain/train_description.h"

namespace core {
namespace analysis {

TicketMatrix buildTicketMatrix(const QVector<TrainRowFields> &trains)
{
    // 列数来自席别表；列号由 core::SeatTypeCatalog::ticketIndex() 统一换算，
    // 不再在本文件里按"枚举值 - EGGNUM"现算。
    constexpr int kTicketColumns = core::SeatTypeCatalog::kTicketColumns;

    TicketMatrix matrix(trains.size());
    for (int i = 0; i < trains.size(); ++i) {
        const TrainRowFields &row = trains[i];
        QVector<int> columns(kTicketColumns, 0);
        const auto &fields = core::SeatTypeCatalog::namedFields();
        for (int field : fields) {
            const QString &text = row[field];
            int value = -1;
            if (text == QStringLiteral("有")) {
                value = 100;
            } else if (!text.isEmpty() && text != QStringLiteral("无")
                       && text != QStringLiteral("*")) {
                value = text.toInt();
            } else if (!text.isEmpty() && text == QStringLiteral("无")) {
                value = 0;
            }
            columns[core::SeatTypeCatalog::ticketIndex(field)] = value;
        }
        matrix[i] = columns;
    }
    return matrix;
}

int ticketCountOf(const TicketMatrix &matrix, int trainIndex, int column)
{
    if (trainIndex < 0 || trainIndex >= matrix.size()) {
        return -1;
    }
    const QVector<int> &row = matrix[trainIndex];
    if (column < 0 || column >= row.size()) {
        return -1;
    }
    return row[column];
}

int countTickets(const TicketMatrix &matrix, int trainIndex, const QVector<int> &columns)
{
    int total = 0;
    for (int column : columns) {
        const int count = ticketCountOf(matrix, trainIndex, column);
        if (count > 0) {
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
