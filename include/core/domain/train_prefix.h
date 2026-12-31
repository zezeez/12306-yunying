#ifndef CORE_DOMAIN_TRAIN_PREFIX_H
#define CORE_DOMAIN_TRAIN_PREFIX_H

#include <QChar>

// 车次字头与旅客列车类别。
//
// 国铁集团新版《列车车次编排规定》把动车组字头从 4 个扩到 7 个（X/G/T/K/D/C/S），
// 普速侧保留 Z/N/V/Y。界面、筛选、优先级判断不得各自比较首字母；
// 这里把「字头代表什么」集中成一张表，以后再调整只改这一处。
namespace core {

enum class TrainCategory {
    NewHighSpeed, // X：350 km/h 以上复兴号
    HighSpeed,    // G：350 km/h 复兴号
    Emu300,       // T：300 km/h 动车组
    Emu250,       // K：200-250 km/h 动车组
    EmuD,         // D：动力集中动车组
    Intercity,    // C：城际
    Suburban,     // S：市郊（市域）
    Express160,   // Z：160 km/h 快速
    Express140,   // N：140 km/h 快速
    Slow120,      // V：120 km/h 普速
    Tourist,      // Y：旅游
    Other         // 其余（L/A 等临客、未识别字头）
};

inline TrainCategory trainCategoryOf(QChar prefix)
{
    switch (prefix.unicode()) {
    case 'X':
        return TrainCategory::NewHighSpeed;
    case 'G':
        return TrainCategory::HighSpeed;
    case 'T':
        return TrainCategory::Emu300;
    case 'K':
        return TrainCategory::Emu250;
    case 'D':
        return TrainCategory::EmuD;
    case 'C':
        return TrainCategory::Intercity;
    case 'S':
        return TrainCategory::Suburban;
    case 'Z':
        return TrainCategory::Express160;
    case 'N':
        return TrainCategory::Express140;
    case 'V':
        return TrainCategory::Slow120;
    case 'Y':
        return TrainCategory::Tourist;
    default:
        return TrainCategory::Other;
    }
}

// 车次类型筛选开关用的键。目前每个字头独立成组，键就是字头本身；
// 未识别的字头（含空车次）统一落到 "O"（其他），与设置页的「其他」复选框对应。
inline QChar trainFilterKey(QChar prefix)
{
    return trainCategoryOf(prefix) == TrainCategory::Other ? QLatin1Char('O') : prefix;
}

// 「X/G 优先」：新版字头里 X、G 都是 350 km/h 及以上的动车组。
inline bool isHighSpeed(QChar prefix)
{
    const TrainCategory category = trainCategoryOf(prefix);
    return category == TrainCategory::NewHighSpeed || category == TrainCategory::HighSpeed;
}

// 「T/K 优先」：新版编排里 T 是 300 km/h、K 是 200-250 km/h 动车组，
// 动车偏好统一按这套动车字头判断，不使用旧的 D 表示。
inline bool isTK(QChar prefix)
{
    const TrainCategory category = trainCategoryOf(prefix);
    return category == TrainCategory::Emu300 || category == TrainCategory::Emu250;
}

} // namespace core

#endif // CORE_DOMAIN_TRAIN_PREFIX_H
