#ifndef CORE_DATA_CONFIG_BINDINGS_H
#define CORE_DATA_CONFIG_BINDINGS_H

#include "core/data/configdata.h"

#include <QList>
#include <QString>
#include <QVariant>

namespace core {

// 一个配置键与 ConfigData 成员之间的双向映射。
//
// schema（config_schema.cpp）声明"有哪些键、什么类型、默认值是多少"，
// 这张表声明"这个键对应模型里的哪个字段"。两处必须覆盖同一组键，
// tests/tst_config.cpp 的 everySchemaKeyHasABinding() 会把漏项变成测试失败，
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

}
#endif // CORE_DATA_CONFIG_BINDINGS_H
