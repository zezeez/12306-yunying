#include "core/config/candidate_end_minutes.h"

namespace core {

const QList<int> &candidateEndMinutes()
{
    static const QList<int> minutes = {
        20, 60, 120, 180, 360, 720, 1440, 2880, 4320, 5760, 7200, 8640, 10080
    };
    return minutes;
}

} // namespace core
