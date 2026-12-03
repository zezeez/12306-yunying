#ifndef CORE_DATA_CONFIG_BINDINGS_H
#define CORE_DATA_CONFIG_BINDINGS_H

#include "core/config/configdata.h"

#include <QList>
#include <QString>
#include <QVariant>

namespace core {

// 一个配置键与 ConfigData 成员之间的双向映射。
//
// schema（config_schema.cpp）声明"有哪些键、什么类型、默认值是多少"，
// 这张表声明"这个键对应模型里的哪个字段"。两处必须覆盖同一组键，
// tests/core/config/tst_config.cpp 的 everySchemaKeyHasABinding() 会把漏项变成测试失败，
// 所以不再出现"schema 加了键、loader 忘了读"这种只有运行时才看得见的漂移。
//
// get == nullptr：该键不由 ConfigData 持有（界面或其它组件自己保存，如已选席别）。
// set == nullptr：装载时忽略，但保存时仍按 get 回写（如已经下线的抓票模式布尔）。
// secret == true：标量在磁盘上必须是密文，装载前解密、保存前加密，模型里一律明文。
struct ConfigBinding {
    const char *key;
    QVariant (*get)(const ConfigData &data);
    void (*set)(ConfigData &data, const QVariant &value);
    bool secret;
};

const QList<ConfigBinding> &configBindings();

const ConfigBinding *findConfigBinding(const QString &key);

// 把「声明的默认值」归一化成 binding.get() 的表示空间再比较。
// 有些绑定不是原样存取成员，而是把多个成员拼成一个值（grab_ticket_time 的
// HH:mm:ss、music_index 的文件名、候选结束分钟的下标）。直接拿 schema 默认值
// 和 modelValue 比，会把这些键永远判成「改过」而反复落盘。这里用一个临时模型
// 走一遍 set→get，得到与 getter 同构的默认值；没有 setter 的键（历史布尔）原样返回。
QVariant normalizedDefaultOf(const ConfigBinding &binding, const QVariant &declaredDefault);

}
#endif // CORE_DATA_CONFIG_BINDINGS_H
