#include "app/state/first_query_rtt.h"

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
    qint64 sum = 0;
    int minValue = 0;
    int maxValue = 0;
    for (int i = 0; i < m_count; ++i) {
        const int sample = m_samples[i];
        sum += sample;
        if (i == 0) {
            minValue = sample;
            maxValue = sample;
        } else {
            if (sample < minValue) {
                minValue = sample;
            }
            if (sample > maxValue) {
                maxValue = sample;
            }
        }
    }
    if (m_count <= kDebounceThreshold) {
        return static_cast<int>(sum / m_count);
    }
    // 去抖：去掉一个最大值与一个最小值（重复极值只各去掉一个）。
    return static_cast<int>((sum - minValue - maxValue) / (m_count - 2));
}

} // namespace app
