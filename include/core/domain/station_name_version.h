#ifndef CORE_DOMAIN_STATION_NAME_VERSION_H
#define CORE_DOMAIN_STATION_NAME_VERSION_H

// station_name.js 的版本号，12306 每次更新车站表都会改这个值。
// 放在 core 里是因为 core/data/sessiondata 用它决定本地车站缓存的
// 文件名，而 core 不能反过来依赖协议头 net/common/endpoints.h。
#define STATIONNAMEVERSION "1.9343"

#endif // CORE_DOMAIN_STATION_NAME_VERSION_H
