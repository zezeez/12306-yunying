#ifndef CORE_SELECTION_TICKET_MATRIX_DATA_H
#define CORE_SELECTION_TICKET_MATRIX_DATA_H

#include <QVector>
#include <cstddef>

#include "core/domain/ticket_count.h"

namespace core {
namespace analysis {

// 扁平余票矩阵：[车次下标][余票矩阵列号] → 余票数。
//
// 约定见 core::TicketCount：kPlenty 表示"有"（充足），kSoldOut 表示售罄，
// kUnknown 表示没有这一席别的数据。
//
// 它是**只读输入**：分析过程不扣减它，每个取票的步骤都在自己的预算副本上算，
// 所以同一份快照重复分析得到同一份答案。
//
// 存储布局：所有车次的行拼成一块连续的 QVector<int>，第 row 车次的第 col 列
// 在 data[row * columns() + col]。相比 QVector<QVector<int>>：
//   * 构建时一次分配，而不是每车次一次分配（500 趟车 = 500 → 1 次分配）；
//   * 一块连续内存，顺序遍历缓存更友好；
//   * 少了每行的 QVector 控制块（指针 + size + alloc）。
// 列数固定为 SeatTypeCatalog::kTicketColumns，由 buildTicketMatrix 传入。
class TicketMatrix
{
public:
    TicketMatrix() = default;
    TicketMatrix(int rows, int columns)
        : m_rows(rows),
          m_columns(columns),
          m_data(static_cast<size_t>(rows) * static_cast<size_t>(columns),
                 core::TicketCount::kSoldOut)
    {
    }

    int rows() const { return m_rows; }
    int columns() const { return m_columns; }
    // 车次数，兼容旧 QVector<QVector<int>>::size() 的调用点。
    int size() const { return m_rows; }
    bool isEmpty() const { return m_rows == 0 || m_columns == 0; }

    // 越界返回 kUnknown，对齐旧 ticketCountOf() 的语义。
    int at(int row, int col) const
    {
        if (row < 0 || row >= m_rows || col < 0 || col >= m_columns) {
            return core::TicketCount::kUnknown;
        }
        return m_data[static_cast<size_t>(row) * static_cast<size_t>(m_columns)
                      + static_cast<size_t>(col)];
    }

    void set(int row, int col, int value)
    {
        m_data[static_cast<size_t>(row) * static_cast<size_t>(m_columns)
               + static_cast<size_t>(col)] = value;
    }

    // 只读行视图：让调用方保留 `row[col]` / `row.size()` 的写法，不必改成 at()。
    // 它只是指向矩阵内部的一段连续 int，不持有所有权；矩阵存活期间有效。
    class Row
    {
    public:
        Row(const int *data, int columns) : m_data(data), m_columns(columns) {}

        int operator[](int col) const
        {
            return (col >= 0 && col < m_columns) ? m_data[col]
                                                 : core::TicketCount::kUnknown;
        }
        int size() const { return m_columns; }
        bool isEmpty() const { return m_columns == 0; }

        // 显式取一份拷贝：席别分配需要可扣减的本地预算副本。
        QVector<int> toVector() const
        {
            QVector<int> out;
            out.reserve(m_columns);
            for (int i = 0; i < m_columns; ++i) {
                out.append(m_data[i]);
            }
            return out;
        }

    private:
        const int *m_data = nullptr;
        int m_columns = 0;
    };

    Row operator[](int row) const
    {
        if (row < 0 || row >= m_rows) {
            return Row(nullptr, 0);
        }
        return Row(m_data.constData() + static_cast<size_t>(row) * static_cast<size_t>(m_columns),
                   m_columns);
    }

private:
    int m_rows = 0;
    int m_columns = 0;
    QVector<int> m_data;
};

} // namespace analysis
} // namespace core

#endif // CORE_SELECTION_TICKET_MATRIX_DATA_H
