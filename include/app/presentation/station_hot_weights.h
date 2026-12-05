#ifndef APP_PRESENTATION_STATION_HOT_WEIGHTS_H
#define APP_PRESENTATION_STATION_HOT_WEIGHTS_H

#include <QByteArray>

// 内置热门站权重：按车站目录里的原始 UTF-8 站名匹配。
// 权重只在构建索引时参与排序，不写入配置、也不随用户使用记录变化。
// 未列出的站返回 0，排序时仍可能有用户使用频次加成。
int stationHotWeight(const QByteArray &stationNameUtf8);

#endif // APP_PRESENTATION_STATION_HOT_WEIGHTS_H
