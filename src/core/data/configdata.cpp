#include "core/data/configdata.h"

struct UserConfig &ConfigData::getUserConfig()
{
    return userConfig;
}

struct UserLoginInfo &ConfigData::getUserLoginInfo()
{
    return loginInfo;
}

void ConfigData::setUserLoginName(QString name)
{
    loginInfo.userName = name;
}

void ConfigData::setUserLoginPaswd(QString passwd)
{
    loginInfo.passwd = passwd;
}

struct GrabTicketSetting &ConfigData::getGrabTicketSetting()
{
    return grabSetting;
}

bool ConfigData::isTimeInRange(int hour, int minute) const
{
    int beginHour = grabSetting.trainPrio.timeRange.beginHour;
    int endHour = grabSetting.trainPrio.timeRange.endHour;
    if (hour >= beginHour && hour <= endHour) {
        int beginMinute = grabSetting.trainPrio.timeRange.beginMinute;
        int endMinute = grabSetting.trainPrio.timeRange.endMinute;
        if (hour == beginHour && hour == endHour) {
            return minute >= beginMinute && minute <= endMinute;
        } else if (hour == beginHour) {
            return minute >= beginMinute;
        } else if (hour == endHour) {
            return minute <= endMinute;
        } else {
            return true;
        }
    } else {
        return false;
    }
}
