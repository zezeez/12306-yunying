#include "app/state/selectionmodel.h"

namespace {

// 只有名字的旧入口合成的身份：不带证件号/票种，只保证展示串与原输入一致。
QList<core::Passenger> passengersFromNames(const QStringList &names)
{
    QList<core::Passenger> items;
    items.reserve(names.size());
    for (const QString &name : names) {
        core::Passenger passenger;
        passenger.passName = name;
        items.append(passenger);
    }
    return items;
}

QStringList namesFromPassengers(const QList<core::Passenger> &items)
{
    QStringList names;
    names.reserve(items.size());
    for (const core::Passenger &passenger : items) {
        names.append(passenger.displayName());
    }
    return names;
}

} // namespace

SelectionModel::SelectionModel(QObject *parent) : QObject(parent)
{
}

const QStringList &SelectionModel::passengers() const
{
    return m_passengers;
}

const QList<core::Passenger> &SelectionModel::passengerItems() const
{
    return m_passengerItems;
}

const QList<QString> &SelectionModel::seatTypes() const
{
    return m_seatTypes;
}

const QList<core::TrainIdentifyKey> &SelectionModel::trainList() const
{
    return m_trainList;
}

const QSet<core::TrainIdentifyKey> &SelectionModel::trainSet() const
{
    return m_trainSet;
}

const QMap<core::TrainIdentifyKey, QString> &SelectionModel::knownTrains() const
{
    return m_knownTrains;
}

const QMap<QString, QString> &SelectionModel::trainNoMap() const
{
    return m_trainNoMap;
}

app::SeatChoice SelectionModel::seatChoice(QChar seatType) const
{
    return m_seatChoices.value(seatType, app::SeatChoice{});
}

SelectionSnapshot SelectionModel::snapshot() const
{
    SelectionSnapshot result;
    result.passengerItems = m_passengerItems;
    result.passengers = m_passengers;
    result.seatTypes = m_seatTypes;
    result.trains = m_trainList;
    result.trainSet = m_trainSet;
    result.knownTrains = m_knownTrains;
    result.trainNoMap = m_trainNoMap;
    result.seatChoices = m_seatChoices;
    return result;
}

void SelectionModel::beginBatch()
{
    ++m_batchDepth;
}

void SelectionModel::endBatch()
{
    if (m_batchDepth > 0) {
        --m_batchDepth;
    }
    if (m_batchDepth == 0) {
        flushDirty();
    }
}

void SelectionModel::markDirty(int flag)
{
    m_dirty |= flag;
    if (m_batchDepth == 0) {
        flushDirty();
    }
}

void SelectionModel::flushDirty()
{
    const int dirty = m_dirty;
    if (dirty == DirtyNone) {
        return;
    }
    m_dirty = DirtyNone;
    if (dirty & DirtyPassengers) {
        emit passengersChanged();
    }
    if (dirty & DirtySeatTypes) {
        emit seatTypesChanged();
    }
    if (dirty & DirtyTrains) {
        emit trainsChanged();
    }
    if (dirty & DirtyKnown) {
        emit knownTrainsChanged();
    }
    if (dirty & DirtySeats) {
        emit seatChoicesChanged();
    }
    emit selectionChanged();
}

void SelectionModel::setPassengers(const QList<core::Passenger> &items)
{
    const QStringList names = namesFromPassengers(items);
    if (m_passengerItems == items && m_passengers == names) {
        return;
    }
    m_passengerItems = items;
    m_passengers = names;
    markDirty(DirtyPassengers);
}

void SelectionModel::setPassengers(const QStringList &names)
{
    const QList<core::Passenger> items = passengersFromNames(names);
    if (m_passengerItems == items && m_passengers == names) {
        return;
    }
    m_passengerItems = items;
    m_passengers = names;
    markDirty(DirtyPassengers);
}

void SelectionModel::setSeatTypes(const QList<QString> &seatTypes)
{
    if (m_seatTypes == seatTypes) {
        return;
    }
    m_seatTypes = seatTypes;
    markDirty(DirtySeatTypes);
}

void SelectionModel::setTrains(const QList<core::TrainIdentifyKey> &trainList,
                               const QSet<core::TrainIdentifyKey> &trainSet)
{
    if (m_trainList == trainList && m_trainSet == trainSet) {
        return;
    }
    m_trainList = trainList;
    m_trainSet = trainSet;
    markDirty(DirtyTrains);
}

void SelectionModel::addKnownTrain(const core::TrainChoice &choice)
{
    const core::TrainIdentifyKey key = choice.label();
    if (key.isEmpty()) {
        return;
    }
    const QString label = choice.displayLabel();
    const bool newKey = !m_knownTrains.contains(key);
    const bool newMap = !m_trainNoMap.contains(choice.code)
        || m_trainNoMap.value(choice.code) != choice.trainNo;
    const bool labelChanged = !newKey && m_knownTrains.value(key) != label;
    if (!newKey && !newMap && !labelChanged) {
        return;
    }
    m_knownTrains.insert(key, label);
    m_trainNoMap.insert(choice.code, choice.trainNo);
    markDirty(DirtyKnown);
}

void SelectionModel::replaceKnownTrains(const QList<core::TrainChoice> &choices)
{
    QMap<core::TrainIdentifyKey, QString> nextKnown;
    QMap<QString, QString> nextTrainNo;
    for (const core::TrainChoice &choice : choices) {
        const core::TrainIdentifyKey key = choice.label();
        if (key.isEmpty()) {
            continue;
        }
        nextKnown.insert(key, choice.displayLabel());
        nextTrainNo.insert(choice.code, choice.trainNo);
    }
    if (nextKnown == m_knownTrains && nextTrainNo == m_trainNoMap) {
        return;
    }
    m_knownTrains = nextKnown;
    m_trainNoMap = nextTrainNo;
    // m_trainList / m_trainSet 保持不变：已选车次不因本轮结果消失而丢选。
    markDirty(DirtyKnown);
}

void SelectionModel::selectTrains(const QList<core::TrainIdentifyKey> &keys)
{
    bool changed = false;
    for (const core::TrainIdentifyKey &key : keys) {
        if (key.isEmpty() || m_trainSet.contains(key)) {
            continue;
        }
        m_trainList.append(key);
        m_trainSet.insert(key);
        changed = true;
    }
    if (changed) {
        markDirty(DirtyTrains);
    }
}

void SelectionModel::unselectTrains(const QList<core::TrainIdentifyKey> &keys)
{
    bool changed = false;
    for (const core::TrainIdentifyKey &key : keys) {
        if (m_trainSet.remove(key)) {
            m_trainList.removeAll(key);
            changed = true;
        }
    }
    if (changed) {
        markDirty(DirtyTrains);
    }
}

void SelectionModel::selectAllKnownTrains()
{
    QList<core::TrainIdentifyKey> added;
    for (auto it = m_knownTrains.constBegin(); it != m_knownTrains.constEnd(); ++it) {
        if (!m_trainSet.contains(it.key())) {
            added.append(it.key());
        }
    }
    selectTrains(added);
}

void SelectionModel::clearSelectedTrains()
{
    if (m_trainList.isEmpty() && m_trainSet.isEmpty()) {
        return;
    }
    m_trainList.clear();
    m_trainSet.clear();
    markDirty(DirtyTrains);
}

void SelectionModel::setSeatChoice(QChar seatType, const app::SeatChoice &choice)
{
    const app::SeatChoice current = m_seatChoices.value(seatType, app::SeatChoice{});
    if (current.seats == choice.seats && current.bedLow == choice.bedLow
        && current.bedMiddle == choice.bedMiddle && current.bedHigh == choice.bedHigh) {
        return;
    }
    m_seatChoices.insert(seatType, choice);
    markDirty(DirtySeats);
}

void SelectionModel::clearForNewQuery()
{
    if (m_trainList.isEmpty() && m_trainSet.isEmpty() && m_knownTrains.isEmpty()
        && m_trainNoMap.isEmpty()) {
        return;
    }
    // 一次性广播：对话框按快照重绘，右侧列表随之清空；车次号映射同时清掉，
    // 下次查询结果到达时由 addKnownTrain 重新填充。
    m_trainList.clear();
    m_trainSet.clear();
    m_knownTrains.clear();
    m_trainNoMap.clear();
    markDirty(DirtyTrains | DirtyKnown);
}

void SelectionModel::clearForSessionChange()
{
    beginBatch();
    setPassengers(QList<core::Passenger>{});
    setSeatTypes({});
    m_trainList.clear();
    m_trainSet.clear();
    m_knownTrains.clear();
    m_trainNoMap.clear();
    m_seatChoices.clear();
    markDirty(DirtyTrains | DirtyKnown | DirtySeats);
    endBatch();
}
