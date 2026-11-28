#ifndef APP_DATA_APPCONFIG_H
#define APP_DATA_APPCONFIG_H

#include "core/data/configdata.h"

class AppConfig
{
public:
    static AppConfig &instance()
    {
        static AppConfig config;
        return config;
    }

    ConfigData &data()
    {
        return configData;
    }

private:
    AppConfig()
    {
        configData.loadFromStore();
    }

    ConfigData configData;
};

#endif // APP_DATA_APPCONFIG_H
