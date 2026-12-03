#ifndef ANALYSIS_H
#define ANALYSIS_H
#include <QVector>
#include <QString>
#include <QSet>
#include "core/protocol/stationcodemap.h"

#include <QStringList>
#include "core/selection/selection_context.h"
#include "core/domain/train_fields.h"
#include "core/protocol/train_row_fields.h"

class Analysis
{
public:
    // trainVec 按值拷贝：原先保存引用，setAnalysisTrain 会改到调用方的容器。
    explicit Analysis(const QVector<QStringList> &trainVec, const core::SelectionContext &selection);
    ~Analysis();
    void setAnalysisTrain(const QVector<QStringList> &trainVec);
    int sufficientTicketPrioSelectTrain(const core::StationCodeMap &stationMap);
    int strictTrainPrioSelectTrain(const core::StationCodeMap &stationMap);
    int strictTravelTimePrioSelectTrain(const core::StationCodeMap &stationMap);
    int strictStartTimePrioSelectTrain(const core::StationCodeMap &stationMap, const QString &trainCode,
                                       const QList<QString> &selectedSeatTypes,
                                       const QSet<QString> &selectedTrains, int passengerCount);
    QVector<std::pair<int, int>> trainSelectSeatType(int trainNoIdx, bool silent,
                                                     const QList<QString> &selectedSeatTypes,
                                                     int passengerCount, QStringList &messages);
    std::pair<QString, QString> generateSubmitTicketInfo(int trainNoIdx, QVector<std::pair<int, int>> &seatVec, QVector<QPair<QString, QChar>> &submitSeatType);
    void initTrainTicketInfo();
    // 余票矩阵是懒加载缓存：每个公开入口先确保它与车次列表一致，
    // 调用方不再需要记得手动初始化。
    void ensureTicketInfo();
    void sufficientSeatTypePrioSelectSeatType(const QVector<int> &selectSeatType,
                                                        QVector<std::pair<int, int>> &seatVec, int trainNoIdx,
                                                        int passengerSize, bool silent = false);
    void strictPriceLowToHighSelectSeatType(const QVector<int> &selectSeatType, QVector<int> priceLowToHigh,
                                                      QVector<std::pair<int, int>> &seatVec, int trainNoIdx,
                                                      int passengerSize, bool silent = false);
    int analysisOneTrain(QVector<std::pair<int, int>> &seatVec, const core::StationCodeMap &stationMap,
                         const QString &trainCode, const QList<QString> &selectedSeatTypes,
                         int passengerCount);
    int analysisTrain(std::pair<QString, QString> &ticketStr, QVector<QPair<QString, QChar>> &submitSeatType, const core::StationCodeMap &stationMap);
    bool mayCandidate(const core::StationCodeMap &stationMap, const QString &date,
                      const QList<QString> &selectedSeatTypes,
                      const QSet<QString> &selectedTrains, QStringList &messages,
                      struct CandidateDateInfo *candidateInfo = nullptr);

private:
    // 行是强类型：越界访问返回空串，不再落到 QStringList::operator[] 的未定义行为。
    QVector<core::TrainRowFields> trainInfoVec;
    QVector<QVector<int>> trainTicketInfo;
    core::SelectionContext m_sel;
};

int seatTypeNameToTicketIndex(const QList<QString> &seatTypeStrList, QVector<int> &seatType);
QString ticketIndexToSeatTypeName(int ticketIndex);
QChar seatTypeNoToCode(enum TrainInfoEnum seatTypeNo);
QChar seatTypeNameToCode(const QString &seatTypeName);
QString seatTypeCodeToName(QChar commitCode);

#endif // ANALYSIS_H
