#ifndef CORE_DOMAIN_GENERAL_SETTING_H
#define CORE_DOMAIN_GENERAL_SETTING_H

#include <QString>

// 与抢票无关的通用偏好：音乐、时间同步、查询时间区间。

struct GeneralSetting {
    bool autoSyncServerTime = true;
    bool playMusic = true;
    bool stopAfterTime = true;
    bool customMusic = false;
    QString musicPath;
    QString customMusicPath;
    QString timeServer = QStringLiteral("ntp1.nim.ac.cn");
    int startTimeRange1 = 0;
    int startTimeRange2 = 24;
};

#endif // CORE_DOMAIN_GENERAL_SETTING_H
