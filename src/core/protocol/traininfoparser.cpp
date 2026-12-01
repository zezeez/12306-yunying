#include "core/protocol/traininfoparser.h"

#include "core/domain/train_fields.h"

QStringList TrainInfoParser::parse(const QString &raw)
{
    return raw.split('|');
}

bool TrainInfoParser::isValid(const QStringList &trainInfo,
                              const TrainInfoParseOptions &options)
{
    if (trainInfo.size() < options.effectiveFieldCount()) {
        return false;
    }
    if (options.requireSecret && trainInfo[ESECRETSTR].isEmpty()) {
        return false;
    }
    if (options.requireTrainCode && trainInfo[ESTATIONTRAINCODE].isEmpty()) {
        return false;
    }
    if (options.requireBookable && trainInfo[ECANWEBBUY] != QStringLiteral("Y")) {
        return false;
    }
    return true;
}

QVector<QStringList> TrainInfoParser::parseList(const QVariantList &rawList,
                                                const TrainInfoParseOptions &options)
{
    QVector<QStringList> parsed;
    parsed.reserve(rawList.size());

    for (const QVariant &raw : rawList) {
        QStringList trainInfo = parse(raw.toString());
        if (isValid(trainInfo, options)) {
            parsed.push_back(trainInfo);
        }
    }
    return parsed;
}
