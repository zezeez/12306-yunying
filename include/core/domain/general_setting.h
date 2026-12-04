#ifndef CORE_DOMAIN_GENERAL_SETTING_H
#define CORE_DOMAIN_GENERAL_SETTING_H

#include <QString>

// 与抢票无关的通用偏好：音乐、时间同步、查询时间区间。

struct GeneralSetting {
    // 自动同步默认关闭：NTP 应答没有密码学认证，能改系统时钟意味着能把
    // 系统时钟往回拨（让过期证书重新有效）。要开由用户在设置里显式勾选。
    bool autoSyncServerTime = false;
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
