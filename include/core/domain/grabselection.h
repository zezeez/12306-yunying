#ifndef CORE_DOMAIN_GRABSELECTION_H
#define CORE_DOMAIN_GRABSELECTION_H

#include <QChar>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

struct GrabSelection
{
    QStringList passengerNames;
    QList<QString> candidateSeatTypes;
    QSet<QString> candidateTrains;
    QChar selectedSeatType;
    QString selectedSeats;
    int bedCounts[3] = {0, 0, 0};
};

#endif // CORE_DOMAIN_GRABSELECTION_H
