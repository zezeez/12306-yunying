#include "app/views/traintablecolumn.h"

int columnOfPriceBucket(core::PriceBucket bucket)
{
    switch (bucket) {
    case core::PriceBucket::SpecialSeat:
        return ESPECIALSEATCOL;
    case core::PriceBucket::PremiumFirst:
        return EPRIFIRSTPRISEATCOL;
    case core::PriceBucket::First:
        return EFIRSTPRISEATCOL;
    case core::PriceBucket::Second:
        return ESECONDPRISEATCOL;
    case core::PriceBucket::DeluxeSoftSleeper:
        return EADVSOFTCROUCHCOL;
    case core::PriceBucket::SoftSleeper:
        return ESOFTCROUCHCOL;
    case core::PriceBucket::HardSleeper:
        return EHARDCROUCHCOL;
    case core::PriceBucket::SoftSeat:
        return ESOFTSEATCOL;
    case core::PriceBucket::HardSeat:
        return EHARDSEATCOL;
    case core::PriceBucket::NoSeat:
        return ENOSEATCOL;
    case core::PriceBucket::Other:
        break;
    }
    return EOTHERCOL;
}
