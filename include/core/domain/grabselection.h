#ifndef CORE_DOMAIN_GRABSELECTION_H
#define CORE_DOMAIN_GRABSELECTION_H

#include <QChar>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include "core/domain/passenger.h"
#include "core/domain/train_identify_key.h"

struct GrabSelection
{
    // 结构化乘车人身份优先；判等走 Passenger::operator==，同名成人/学生互不串。
    QList<core::Passenger> passengerItems;
    // 展示串/旧调用方保留：仅用于按名分组与兼容旧的持久化配置。
    QStringList passengerNames;
    QList<QString> candidateSeatTypes;
    // 候补关注的车次：结构化身份，与选车算法用的是同一组字段。
    QSet<core::TrainIdentifyKey> candidateTrains;
    QChar selectedSeatType;
    QString selectedSeats;
    int bedCounts[3] = {0, 0, 0};
};

#endif // CORE_DOMAIN_GRABSELECTION_H
