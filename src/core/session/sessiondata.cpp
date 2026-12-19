#include "core/config/data_paths.h"
#include "core/session/sessiondata.h"
#include "core/domain/station_name_version.h"

SessionData::SessionData()
    : stationVersion(STATIONNAMEVERSION)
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

void SessionData::clearPassengers()
{
    passenger.clear();
    djPassenger.clear();
}

void SessionData::clearSessionState()
{
    // N36：只清账号相关的共享数据；车站码表是跨账号的本地目录缓存，保留。
    clearPassengers();
    apptk.clear();
    uamtk.clear();
    // R2-P1-10：会话作废，递增代次。发起时冻结旧 epoch 的跨域异步回包
    // （乘车人/保活/STUN）在入口比对时发现失配，会被丢弃。
    m_sessionEpoch.invalidate();
}

