#ifndef APP_DATA_SESSIONDATA_H
#define APP_DATA_SESSIONDATA_H

#include "core/domain/data_types.h"
#include <QByteArray>

class SessionData
{
public:
    SessionData();

    void setStationCode(const QByteArray &staName, const QByteArray &staCode);
    PassengerInfo setPassengerInfo(QVariantMap &map);
    bool whatsSelect(bool onlyNormal, const GrabTicketSetting &grabSetting) const;

    QHash<QString, QString> *getStaCode();
    QString getApptk() const;
    void setApptk(const QString &tk);
    QString getUamtk() const;
    void setUamtk(const QString &tk);

    void setRunStatus(enum RUNSTATUSE status);
    void recoverRunStatus();

    // 车站名称缓存文件路径（原先是 12306.h 里依赖隐式局部变量 station_version 的宏）
    QString stationNameFilePath() const;

    QHash<QString, QString> staCode;
    QString stationVersion;
    struct SubmitTicketInfo submitTicketInfo;
    struct CandidateInfo candidateInfo;
    QVector<PassengerInfo> passenger;
    QVector<PassengerInfo> djPassenger;
    QString apptk;
    QString uamtk;
    enum RUNSTATUSE runStatus;
    enum RUNSTATUSE lastRunStatus;
    enum RUNSTATUSE candidateRunStatus;
    bool lastRunSuccess;
};

#endif // APP_DATA_SESSIONDATA_H
