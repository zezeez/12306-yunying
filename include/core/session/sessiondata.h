#ifndef APP_DATA_SESSIONDATA_H
#define APP_DATA_SESSIONDATA_H

#include "core/domain/grab_setting.h"
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVariantMap>
#include <QVector>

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

    // 车站名称缓存文件路径（原先是 net/common/endpoints.h 里依赖隐式局部变量 station_version 的宏）
    QString stationNameFilePath() const;

    // 这里只放跨会话/跨流程的共享数据：车站码表、乘车人名册、登录令牌。
    // 每轮的提交草稿、服务端令牌与候补累积数据已分别归 orderContext /
    // candidateContext 所有（见 core/orderflow/flow_context.h），不再在此并存。
    QHash<QString, QString> staCode;
    QString stationVersion;
    QVector<PassengerInfo> passenger;
    QVector<PassengerInfo> djPassenger;
    QString apptk;
    QString uamtk;
};

#endif // APP_DATA_SESSIONDATA_H
