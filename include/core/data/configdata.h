#ifndef APP_DATA_CONFIGDATA_H
#define APP_DATA_CONFIGDATA_H

#include "core/domain/data_types.h"

class ConfigData
{
public:
    // 启动时从 ConfigStore 装载一次，之后界面直接改这里的字段。
    // 默认值只在 config_schema.cpp 里声明一次，这里不重复写死。
    void loadFromStore();

    struct UserConfig &getUserConfig();
    struct UserLoginInfo &getUserLoginInfo();
    // 只读重载：网络线程拿到的是 const 快照，只能走这两个版本。
    const struct UserConfig &getUserConfig() const;
    const struct UserLoginInfo &getUserLoginInfo() const;
    void setUserLoginName(QString name);
    void setUserLoginPaswd(QString passwd);
    struct GrabTicketSetting &getGrabTicketSetting();
    const struct GrabTicketSetting &getGrabTicketSetting() const;

    struct UserConfig userConfig;
    struct UserLoginInfo loginInfo;
    struct GrabTicketSetting grabSetting;
    struct GeneralSetting generalSetting;
    struct CandidateSetting candidateSetting;
    struct NotifySetting notifySetting;
    struct PaySetting paySetting;
};

#endif // APP_DATA_CONFIGDATA_H
