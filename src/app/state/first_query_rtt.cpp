#include "app/state/first_query_rtt.h"

namespace app {

void FirstQueryRttStore::addSample(int milliseconds)
{
    if (milliseconds <= 0) {
        return;
    }
    m_sampleSum += milliseconds;
    ++m_sampleCount;
}

void FirstQueryRttStore::clear()
{
    m_sampleSum = 0;
    m_sampleCount = 0;
}

int FirstQueryRttStore::averageMs() const
{
    if (m_sampleCount <= 0) {
        return -1;
    }
    return static_cast<int>(m_sampleSum / m_sampleCount);
}

} // namespace app
