#ifndef CORE_DOMAIN_TRAIN_IDENTIFY_KEY_H
#define CORE_DOMAIN_TRAIN_IDENTIFY_KEY_H

#include <QDebug>
#include <QMetaType>
#include <QString>

namespace core {

// 一趟车的结构化身份：车次号 + 出发站 + 到达站。
//
// 失效场景：这个身份是一个拼出来的字符串（"G1 (北京南 上海虹桥)"），同一个串同时
// 承担三种职责：给人看的展示文本、给选车算法用的选择键、给冻结表用的键。
// 三种职责共用一个串，就必然出现"界面拼出来的和算法算出来的差一个右括号"
// 这类失配；而且从失配的串里根本看不出是哪一趟车对不上，只能靠人眼比对。
//
// 现在身份是结构化的：三个字段各自独立，相等性由字段比较得出，不依赖任何
// 拼接格式。展示文本由 core::trainKeyText / core::trainLabelWithTime 单独
// 负责，怎么改都不会影响键；键也不再需要反解析回字段。
class TrainIdentifyKey
{
public:
    TrainIdentifyKey() = default;
    TrainIdentifyKey(QString trainCode, QString fromStationName, QString toStationName);

    // 车次号（如 G1）。注意这不是 12306 内部编号（ETRAINNO），后者在
    // core::TrainChoice::trainNo 里，两个字段不要混用。
    const QString &trainCode() const { return m_trainCode; }
    const QString &fromStationName() const { return m_fromStationName; }
    const QString &toStationName() const { return m_toStationName; }

    // 空键：不指向任何一趟车（三个字段都为空）。
    bool isEmpty() const;

    bool operator==(const TrainIdentifyKey &other) const;
    bool operator!=(const TrainIdentifyKey &other) const;
    // 供 QMap 使用：与相等性保持一致，同一趟车永远落在同一个位置。
    bool operator<(const TrainIdentifyKey &other) const;

private:
    QString m_trainCode;
    QString m_fromStationName;
    QString m_toStationName;
};

// QSet / QHash 的键需要哈希。放在 core 命名空间里，由 ADL 找到。
// 注意这里必须写成 ::qHash：不加限定会解析到本函数自己，递归到爆栈。
inline size_t qHash(const TrainIdentifyKey &key, size_t seed = 0) noexcept
{
    size_t h = ::qHash(key.trainCode(), seed);
    h = ::qHash(key.fromStationName(), h + 1);
    h = ::qHash(key.toStationName(), h + 1);
    return h;
}

// QTest 的 QCOMPARE 需要能把键打印出来，否则比较失败时看不到差异所在。
// 必须是自由函数（非模板），Qt 才能在 ADL 里找到它。
inline QDebug operator<<(QDebug dbg, const TrainIdentifyKey &key)
{
    QDebugStateSaver saver(dbg);
    dbg.nospace();
    dbg << "TrainIdentifyKey(" << key.trainCode() << ", " << key.fromStationName()
        << ", " << key.toStationName() << ")";
    return dbg;
}

} // namespace core

// 界面列表把选中的车次身份存在 QVariant 里，需要元类型注册
// （见 doublelistwidget.h）。冻结车次表不再对外发信号，这一注册与它无关。
Q_DECLARE_METATYPE(core::TrainIdentifyKey)

#endif // CORE_DOMAIN_TRAIN_IDENTIFY_KEY_H
