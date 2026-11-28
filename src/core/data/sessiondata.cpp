#include "core/data/sessiondata.h"
#include "core/domain/station_name_version.h"

SessionData::SessionData()
    : stationVersion(STATIONNAMEVERSION),
      runStatus(EINIT),
      lastRunStatus(EINIT),
      candidateRunStatus(EINIT),
      lastRunSuccess(false)
{
}

void SessionData::setStationCode(const QByteArray &name, const QByteArray &code)
{
    staCode.insert(QString::fromUtf8(name), QString::fromUtf8(code));
}

QString SessionData::stationNameFilePath() const
{
    return getAppDataPath() + "/station_name_" + stationVersion + ".txt";
}

PassengerInfo SessionData::setPassengerInfo(QVariantMap &map)
{
    PassengerInfo pinfo;

    pinfo.allEncStr = map[QLatin1String("allEncStr")].toString();
    pinfo.passName = map[QLatin1String("passenger_name")].toString();
    pinfo.passIdTypeCode = map[QLatin1String("passenger_id_type_code")].toString();
    pinfo.passIdTypeName = map[QLatin1String("passenger_id_type_name")].toString();
    pinfo.passIdNo = map[QLatin1String("passenger_id_no")].toString();
    pinfo.passType = map[QLatin1String("passenger_type")].toString();
    pinfo.passTypeName = map[QLatin1String("passenger_type_name")].toString();
    pinfo.mobile = map[QLatin1String("mobile_no")].toString();
    pinfo.phone = map[QLatin1String("phone_no")].toString();
    pinfo.indexId = map[QLatin1String("index_id")].toString();

    return pinfo;
}

bool SessionData::whatsSelect(bool onlyNormal, const GrabTicketSetting &grabSetting) const
{
    if (onlyNormal) {
        if (djPassenger.isEmpty()) {
            return true;
        }
        return !grabSetting.selectedPassenger.isEmpty();
    }
    return !grabSetting.selectedDjPassenger.isEmpty();
}

QHash<QString, QString> *SessionData::getStaCode()
{
    return &staCode;
}

QString SessionData::getApptk() const
{
    return apptk;
}

void SessionData::setApptk(const QString &tk)
{
    apptk = tk;
}

QString SessionData::getUamtk() const
{
    return uamtk;
}

void SessionData::setUamtk(const QString &tk)
{
    uamtk = tk;
}

void SessionData::setRunStatus(enum RUNSTATUSE status)
{
    lastRunStatus = runStatus;
    runStatus = status;
}

void SessionData::recoverRunStatus()
{
    runStatus = lastRunStatus;
}
