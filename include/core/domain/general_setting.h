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
    // 只过滤表格显示：12306 按城市查询会混进同城其它站（查“北京”返回
    // 北京南/北京西），开启后只显示站名与查询站名精确相等的车次。
    bool filterSameCityStation = false;
};

#endif // CORE_DOMAIN_GENERAL_SETTING_H
