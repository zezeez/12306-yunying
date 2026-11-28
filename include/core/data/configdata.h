#ifndef APP_DATA_CONFIGDATA_H
#define APP_DATA_CONFIGDATA_H

#include "core/domain/data_types.h"

class ConfigData
{
public:
    struct UserConfig &getUserConfig();
    struct UserLoginInfo &getUserLoginInfo();
    void setUserLoginName(QString name);
    void setUserLoginPaswd(QString passwd);
    struct GrabTicketSetting &getGrabTicketSetting();
    bool isTimeInRange(int hour, int minute) const;

    struct UserConfig userConfig;
    struct UserLoginInfo loginInfo;
    struct GrabTicketSetting grabSetting;
    struct GeneralSetting generalSetting;
    struct CandidateSetting candidateSetting;
    struct NotifySetting notifySetting;
    struct PaySetting paySetting;
};

#endif // APP_DATA_CONFIGDATA_H
