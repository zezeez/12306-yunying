#ifndef CORE_PROTOCOL_TRAININFOPARSER_H
#define CORE_PROTOCOL_TRAININFOPARSER_H

#include "core/domain/train_fields.h"

#include <QStringList>
#include <QVariantList>
#include <QVector>

// 解析选项。
//
// requiredFields 是「消费者会访问到的最大下标 + 1」，由消费者声明（用 core::kTrainRow*
// 常量表达），isValid() 取 max(minimumFields, requiredFields) 作为行长度下限。
// 这样「解析器说这行有效」就等价于「消费者按枚举访问不会越界」，不再靠调用点自觉。
struct TrainInfoParseOptions
{
    int requiredFields = ETRAININFOMAX;
    int minimumFields = ETRAININFOMAX;
    bool requireSecret = false;
    bool requireTrainCode = false;
    bool requireBookable = false;

    // 需要访问到 fieldIndex 的消费者用这个构造，避免手填数字。
    static TrainInfoParseOptions forConsumer(int requiredFieldsIndexPlusOne)
    {
        TrainInfoParseOptions options;
        options.requiredFields = requiredFieldsIndexPlusOne;
        options.minimumFields = requiredFieldsIndexPlusOne;
        return options;
    }

    int effectiveFieldCount() const
    {
        return minimumFields > requiredFields ? minimumFields : requiredFields;
    }
};

class TrainInfoParser
{
public:
    static QStringList parse(const QString &raw);
    static bool isValid(const QStringList &trainInfo,
                        const TrainInfoParseOptions &options);
    static QVector<QStringList> parseList(const QVariantList &rawList,
                                          const TrainInfoParseOptions &options);
    // 直接解析字符串行（QJsonArray 专用路径）：避免先转 QVariant 再 toString。
    static QVector<QStringList> parseStringList(const QStringList &rawLines,
                                                const TrainInfoParseOptions &options);
};

#endif // CORE_PROTOCOL_TRAININFOPARSER_H
