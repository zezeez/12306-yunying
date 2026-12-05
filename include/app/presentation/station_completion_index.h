#ifndef APP_PRESENTATION_STATION_COMPLETION_INDEX_H
#define APP_PRESENTATION_STATION_COMPLETION_INDEX_H

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

struct StationDirectory;

// 一条补全候选。weight 是排序的第一关键字：内置热门权重 + 用户使用次数加成。
// rank/key 只用于权重相同时的稳定排序，不影响候选是否出现。
struct StationCompletionCandidate {
    QString display;
    QByteArray name;
    int weight = 0;
    int rank = 0;
    QByteArray key;
};

// 站名补全的只读前缀索引。
//
// 同一个车站会以站名、全拼、简拼三条 key 出现，三者都指向同一个展示串。
// 索引只在车站目录变化时构建一次，由多个 InputCompleter 共享；
// 用户使用次数变化时只重算权重，不重建索引和 key 排序。
class StationCompletionIndex
{
public:
    struct Entry {
        QByteArray key;
        int station = -1;
        int rank = 0;
    };

    static std::shared_ptr<StationCompletionIndex> build(
        const StationDirectory &dir,
        const QHash<QByteArray, int> &usage = {});

    // 用最新的使用次数刷新权重；不改动索引结构，可在界面线程随时调用。
    void applyUsage(const QHash<QByteArray, int> &usage);

    // 返回按权重降序排列的候选；结果按车站去重并限长。
    QVector<StationCompletionCandidate> candidates(const QByteArray &prefix) const;
    QStringList complete(const QByteArray &prefix) const;

    // 从展示串反查站名 UTF-8 字节，供选中候选后记录使用次数。
    QByteArray nameOf(const QString &display) const;

private:
    QVector<Entry> m_nameEntries;
    QVector<Entry> m_fullEntries;
    QVector<Entry> m_simpleEntries;
    QVector<QByteArray> m_nameByStation;
    QVector<QString> m_displayByStation;
    QVector<int> m_weightByStation;
    QHash<QString, int> m_stationByDisplay;

    static void appendEntry(QVector<Entry> &out, const QByteArray &key, int station, int rank);
    void collectFrom(const QVector<Entry> &entries,
                     const QByteArray &prefix,
                     QVector<StationCompletionCandidate> &out) const;
};

#endif // APP_PRESENTATION_STATION_COMPLETION_INDEX_H
