#ifndef CORE_DOMAIN_PASSENGER_H
#define CORE_DOMAIN_PASSENGER_H

#include <QString>

namespace core {

struct Passenger
{
    bool operator==(const Passenger &other) const
    {
        return passName == other.passName && passIdNo == other.passIdNo;
    }

    QString allEncStr;
    QString passName;
    QString code;
    QString passIdTypeName;
    QString passIdTypeCode;
    QString passIdNo;
    QString passType;
    QString passTypeName;
    QString mobile;
    QString phone;
    QString indexId;
};

}

using PassengerInfo = core::Passenger;

#endif // CORE_DOMAIN_PASSENGER_H
