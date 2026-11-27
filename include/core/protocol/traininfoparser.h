#ifndef CORE_PROTOCOL_TRAININFOPARSER_H
#define CORE_PROTOCOL_TRAININFOPARSER_H

#include <QStringList>
#include <QVariantList>
#include <QVector>

struct TrainInfoParseOptions
{
    int minimumFields = 56;
    bool requireSecret = false;
    bool requireTrainCode = false;
    bool requireBookable = false;
};

class TrainInfoParser
{
public:
    static QStringList parse(const QString &raw);
    static bool isValid(const QStringList &trainInfo,
                        const TrainInfoParseOptions &options);
    static QVector<QStringList> parseList(const QVariantList &rawList,
                                          const TrainInfoParseOptions &options);
};

#endif // CORE_PROTOCOL_TRAININFOPARSER_H
