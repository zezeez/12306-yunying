#ifndef CORE_DOMAIN_GRABSELECTION_H
#define CORE_DOMAIN_GRABSELECTION_H

#include <QChar>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include "core/domain/train_identify_key.h"

struct GrabSelection
{
    QStringList passengerNames;
    QList<QString> candidateSeatTypes;
    // 候补关注的车次：结构化身份，与选车算法用的是同一组字段。
    QSet<core::TrainIdentifyKey> candidateTrains;
    QChar selectedSeatType;
    QString selectedSeats;
    int bedCounts[3] = {0, 0, 0};
};

#endif // CORE_DOMAIN_GRABSELECTION_H
