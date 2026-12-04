#include "core/domain/train_identify_key.h"

#include <utility>

namespace core {

TrainIdentifyKey::TrainIdentifyKey(QString trainCode, QString fromStationName, QString toStationName)
    : m_trainCode(std::move(trainCode))
    , m_fromStationName(std::move(fromStationName))
    , m_toStationName(std::move(toStationName))
{
}

bool TrainIdentifyKey::isEmpty() const
{
    return m_trainCode.isEmpty() && m_fromStationName.isEmpty() && m_toStationName.isEmpty();
}

bool TrainIdentifyKey::operator==(const TrainIdentifyKey &other) const
{
    return m_trainCode == other.m_trainCode
           && m_fromStationName == other.m_fromStationName
           && m_toStationName == other.m_toStationName;
}

bool TrainIdentifyKey::operator!=(const TrainIdentifyKey &other) const
{
    return !(*this == other);
}

bool TrainIdentifyKey::operator<(const TrainIdentifyKey &other) const
{
    if (m_trainCode != other.m_trainCode) {
        return m_trainCode < other.m_trainCode;
    }
    if (m_fromStationName != other.m_fromStationName) {
        return m_fromStationName < other.m_fromStationName;
    }
    return m_toStationName < other.m_toStationName;
}

} // namespace core
