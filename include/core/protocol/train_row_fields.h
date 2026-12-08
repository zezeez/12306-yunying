#ifndef CORE_PROTOCOL_TRAIN_ROW_FIELDS_H
#define CORE_PROTOCOL_TRAIN_ROW_FIELDS_H

#include "core/domain/train_fields.h"

#include <QDebug>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>

// 余票数据的一行。
//
// 为什么要有这个类型：解析器的「这行有效」契约（TrainInfoParseOptions::minimumFields）
// 和消费者的字段依赖（Analysis 里按 TrainInfoEnum 取下标）原先没有任何绑定，
// 调用点可以把下限定得比下游访问低——候补改签就踩过这个坑：只要求 35 个字段，
// 却在 mayCandidate() 里读 37/38，release 下是未定义行为。
//
// 现在行本身带边界：越界访问返回空串并告警，不再越界；同时提供 requiredFields 契约，
// 让「消费者需要访问到哪个下标」成为显式声明（core::kTrainRow* 常量）。
namespace core {

class TrainRowFields
{
public:
    TrainRowFields() = default;
    explicit TrainRowFields(const QStringList &fields) : m_fields(fields) {}

    static TrainRowFields fromList(const QStringList &fields) { return TrainRowFields(fields); }

    int size() const { return m_fields.size(); }
    bool isEmpty() const { return m_fields.isEmpty(); }
    bool empty() const { return m_fields.isEmpty(); }
    bool isNull() const { return m_fields.isEmpty(); }
    bool containsField(int fieldIndex) const
    {
        return fieldIndex >= 0 && fieldIndex < m_fields.size();
    }

    // 带边界检查的访问：越界返回空串，且每个下标只告警一次。
    const QString &at(int fieldIndex) const
    {
        if (!containsField(fieldIndex)) {
            warnOutOfRange(fieldIndex);
            return emptyString();
        }
        return m_fields.at(fieldIndex);
    }

    const QString &operator[](int fieldIndex) const { return at(fieldIndex); }

    QString value(int fieldIndex) const { return at(fieldIndex); }

    const QStringList &raw() const { return m_fields; }
    QStringList &raw() { return m_fields; }

    // requiredFields 是「消费者会访问到的最大下标 + 1」。
    bool satisfies(int requiredFields) const { return m_fields.size() >= requiredFields; }

    // 保留旧名字，语义与 satisfies 一致。
    bool hasFields(int requiredFields) const { return satisfies(requiredFields); }

private:
    static const QString &emptyString()
    {
        static const QString empty;
        return empty;
    }

    void warnOutOfRange(int fieldIndex) const
    {
        enum { kTracked = 64 };
        // GUI 与网络线程都会解析车次行，去抖标记必须无锁安全：
        // bool 数组的读-改-写是数据竞争，CAS 保证「每个下标只警告一次」。
        static std::atomic<bool> warned[kTracked] = {};
        if (fieldIndex >= 0 && fieldIndex < kTracked) {
            bool expected = false;
            if (!warned[fieldIndex].compare_exchange_strong(expected, true)) {
                return;
            }
        }
        qWarning() << "train row field access out of range: index" << fieldIndex
                   << "row size" << m_fields.size() << "-returned empty string";
    }

    QStringList m_fields;
};

// 消费者声明的字段需求。用枚举表达式而不是魔数，协议字段顺序变化时编译器会跟上。
constexpr int kTrainRowAllFields = int(ETRAININFOMAX);
constexpr int kTrainRowSeatFields = int(ECANDIDATESEATLIMIT) + 1; // 含候补标志 37 / 候补席别上限 38
constexpr int kTrainRowSecretFields = int(ECANDIDATETRAINFLAG) + 1;
constexpr int kTrainRowBasicFields = int(ESTARTTIME) + 1;

inline QVector<TrainRowFields> trainRowsFromLists(const QVector<QStringList> &lists)
{
    QVector<TrainRowFields> rows;
    rows.reserve(lists.size());
    for (const QStringList &row : lists) {
        rows.push_back(TrainRowFields::fromList(row));
    }
    return rows;
}

} // namespace core

#endif // CORE_PROTOCOL_TRAIN_ROW_FIELDS_H
