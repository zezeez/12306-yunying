#include "app/state/selectionmodel.h"

SelectionModel::SelectionModel(QObject *parent) : QObject(parent)
{
}

const QStringList &SelectionModel::passengers() const
{
    return m_passengers;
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

void SelectionModel::setPassengers(const QStringList &names)
{
    if (m_passengers == names) {
        return;
    }
    m_passengers = names;
    emit passengersChanged();
}

void SelectionModel::setSeatTypes(const QList<QString> &seatTypes)
{
    if (m_seatTypes == seatTypes) {
        return;
    }
    m_seatTypes = seatTypes;
    emit seatTypesChanged();
}

void SelectionModel::setTrains(const QList<core::TrainIdentifyKey> &trainList,
                               const QSet<core::TrainIdentifyKey> &trainSet)
{
    if (m_trainList == trainList && m_trainSet == trainSet) {
        return;
    }
    m_trainList = trainList;
    m_trainSet = trainSet;
    emit trainsChanged();
}
