#include "app/presentation/station_completion_index.h"

#include "app/presentation/station_hot_weights.h"
#include "core/domain/station_directory.h"

#include <QSet>

#include <algorithm>

namespace {

constexpr int kMaxResults = 50;
constexpr int kUsageWeightPerRecord = 5;
constexpr int kUsageWeightCap = 30;

// 简拼 < 全拼 < 站名：权重相同时保留原有的来源优先级。
constexpr int kRankSimple = 0;
constexpr int kRankFull = 1;
constexpr int kRankName = 2;

int usageWeight(int count)
{
    return qBound(0, count, kUsageWeightCap) * kUsageWeightPerRecord;
}

} // namespace

std::shared_ptr<StationCompletionIndex> StationCompletionIndex::build(
    const StationDirectory &dir, const QHash<QByteArray, int> &usage)
{
    auto index = std::make_shared<StationCompletionIndex>();
    index->m_displayByStation.reserve(dir.entries.size());
    index->m_nameByStation.reserve(dir.entries.size());

    for (int i = 0; i < dir.entries.size(); ++i) {
        const StationEntry &station = dir.entries.at(i);
        const QString display = QString::fromUtf8(station.name)
            + QStringLiteral(" ") + QString::fromUtf8(station.fullPinYin);
        index->m_displayByStation.append(display);
        index->m_nameByStation.append(station.name);
        index->m_stationByDisplay.insert(display, i);

        appendEntry(index->m_simpleEntries, station.simplePinYin.toLower(), i, kRankSimple);
        appendEntry(index->m_fullEntries, station.fullPinYin.toLower(), i, kRankFull);
        appendEntry(index->m_nameEntries, station.name.toLower(), i, kRankName);
    }

    const auto less = [](const Entry &lhs, const Entry &rhs) { return lhs.key < rhs.key; };
    std::sort(index->m_simpleEntries.begin(), index->m_simpleEntries.end(), less);
    std::sort(index->m_fullEntries.begin(), index->m_fullEntries.end(), less);
    std::sort(index->m_nameEntries.begin(), index->m_nameEntries.end(), less);

    index->applyUsage(usage);
    return index;
}

void StationCompletionIndex::applyUsage(const QHash<QByteArray, int> &usage)
{
    m_weightByStation.resize(m_nameByStation.size());
    for (int i = 0; i < m_nameByStation.size(); ++i) {
        const QByteArray &name = m_nameByStation.at(i);
        m_weightByStation[i] = stationHotWeight(name) + usageWeight(usage.value(name, 0));
    }
}

QByteArray StationCompletionIndex::nameOf(const QString &display) const
{
    const int station = m_stationByDisplay.value(display, -1);
    if (station < 0 || station >= m_nameByStation.size())
    {
        return {};
    }
    return m_nameByStation.at(station);
}

QVector<StationCompletionCandidate> StationCompletionIndex::candidates(const QByteArray &prefix) const
{
    QVector<StationCompletionCandidate> result;
    if (prefix.isEmpty())
    {
        return result;
    }

    const QByteArray lowered = prefix.toLower();
    collectFrom(m_simpleEntries, lowered, result);
    collectFrom(m_fullEntries, lowered, result);
    collectFrom(m_nameEntries, lowered, result);

    const auto less = [](const StationCompletionCandidate& lhs, const StationCompletionCandidate& rhs)
    {
        if (lhs.weight != rhs.weight)
        {
            return lhs.weight > rhs.weight;
        }
        if (lhs.rank != rhs.rank)
        {
            return lhs.rank < rhs.rank;
        }
        return lhs.key < rhs.key;
    };
    std::sort(result.begin(), result.end(), less);

    QVector<StationCompletionCandidate> unique;
    unique.reserve(qMin(result.size(), kMaxResults));
    QSet<QByteArray> seen;
    for (StationCompletionCandidate &candidate : result) {
        if (seen.contains(candidate.name))
        {
            continue;
        }
        seen.insert(candidate.name);
        unique.append(std::move(candidate));
        if (unique.size() >= kMaxResults)
        {
            break;
        }
    }
    return unique;
}

QStringList StationCompletionIndex::complete(const QByteArray &prefix) const
{
    QStringList result;
    const auto &items = candidates(prefix);
    for (const StationCompletionCandidate &candidate : items) {
        result.append(candidate.display);
    }
    return result;
}

void StationCompletionIndex::appendEntry(QVector<Entry> &out, const QByteArray &key,
                                         int station, int rank)
{
    if (key.isEmpty())
    {
        return;
    }
    out.append(Entry{key, station, rank});
}

void StationCompletionIndex::collectFrom(const QVector<Entry> &entries,
                                         const QByteArray &prefix,
                                         QVector<StationCompletionCandidate> &out) const
{
    auto it = std::lower_bound(entries.cbegin(), entries.cend(), prefix,
                               [](const Entry &entry, const QByteArray &value) {
                                   return entry.key < value;
                               });
    for (; it != entries.cend() && it->key.startsWith(prefix); ++it) {
        const int station = it->station;
        if (station < 0 || station >= m_displayByStation.size())
        {
            continue;
        }
        out.append(StationCompletionCandidate{
            m_displayByStation.at(station), m_nameByStation.at(station),
            m_weightByStation.at(station), it->rank, it->key});
    }
}
