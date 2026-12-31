#include "app/state/first_query_rtt.h"

#include <algorithm>
#include <QtGlobal>

namespace app {

void FirstQueryRttStore::addSample(int milliseconds)
{
    if (milliseconds <= 0) {
        return;
    }
    m_samples[m_next] = milliseconds;
    m_next = (m_next + 1) % kCapacity;
    if (m_count < kCapacity) {
        ++m_count;
    }
}

void FirstQueryRttStore::clear()
{
    m_next = 0;
    m_count = 0;
}

int FirstQueryRttStore::averageMs() const
{
    if (m_count <= 0) {
        return -1;
    }
    // Hodges–Lehmann：所有两两均值 (xi + xj) / 2（i <= j）的中位数。
    // 为保持整数运算且避免逐项除法的舍入累积，先存两两和，取中位后再除以 2。
    constexpr int kMaxPairs = kCapacity * (kCapacity + 1) / 2;
    qint64 sums[kMaxPairs];
    int count = 0;
    for (int i = 0; i < m_count; ++i) {
        for (int j = i; j < m_count; ++j) {
            sums[count++] = static_cast<qint64>(m_samples[i]) + m_samples[j];
        }
    }
    std::sort(sums, sums + count);
    const int mid = count / 2;
    if ((count % 2) == 0) {
        // 偶数个两两和：取中间两个的均值，即 (a/2 + b/2) / 2 = (a + b) / 4。
        return static_cast<int>((sums[mid - 1] + sums[mid]) / 4);
    }
    return static_cast<int>(sums[mid] / 2);
}

} // namespace app
