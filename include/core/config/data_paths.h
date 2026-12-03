#ifndef CORE_DATA_DATA_PATHS_H
#define CORE_DATA_DATA_PATHS_H

#include <QString>

// 应用数据目录与缓存目录；实现在 src/core/config/data_paths.cpp。
// 这两个函数过去声明在 domain/data_types.h（纯值类型头）里，与实现不同名也不同域，
// 现按 include/ 与 src/ 同构镜像归位到 core/data。
QString getAppDataPath();
QString getAppCachePath();

#endif // CORE_DATA_DATA_PATHS_H
