#ifndef CORE_DOMAIN_CANDIDATE_INFO_H
#define CORE_DOMAIN_CANDIDATE_INFO_H

#include <QMetaType>
#include <QString>
#include <QVector>

// 候补提交所需的乘车人与车次信息。
//
// 失效场景：与配置、支付、通知混在 data_types.h 里；候补流程的上下文直接依赖它，
// 但配置层并不需要——拆开后两边各取所需。

struct CandidateTrainInfo
{
    QString trainCode;
    QString secretStr;
    QVector<QChar> seatType;
};

struct CandidateDateInfo {
    QVector<struct CandidateTrainInfo> train;
    QString date;
    bool hasUpdate = false;
};

Q_DECLARE_METATYPE(CandidateDateInfo)

struct CandidateInfo {
    QVector<struct CandidateDateInfo> diffDateTrain;
    QString submitSecretStr;
    QVector<QString> passengers;
    QVector<QChar> allSeatType;
};

#endif // CORE_DOMAIN_CANDIDATE_INFO_H
