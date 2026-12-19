#ifndef APP_DATA_SESSIONDATA_H
#define APP_DATA_SESSIONDATA_H

#include "core/domain/passenger.h"
#include "core/flow/request_token.h"
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <cstdint>

class SessionData
{
public:
    SessionData();

    void setStationCode(const QByteArray &staName, const QByteArray &staCode);
    PassengerInfo setPassengerInfo(QVariantMap &map);

    QHash<QString, QString> *getStaCode();
    QString getApptk() const;
    void setApptk(const QString &tk);
    QString getUamtk() const;
    void setUamtk(const QString &tk);

    // N36：注销/登录失效时清空跨会话共享数据。车站码表是本地目录缓存，
    // 与账号无关，保留；乘车人名册、apptk/uamtk 属于上一账号，必须清掉，
    // 否则下一账号的查询分析/下单会复用上一账号的凭据与乘车人。
    void clearSessionState();
    // getPassengerInfoReply 入口先清旧乘车人再按结果写入：只动名册，
    // 不能碰 apptk/uamtk（下单流程还要用），否则清掉正在用的登录令牌。
    void clearPassengers();

    // R2-P1-10：会话级代次。clearSessionState()（logout/登录失效）会递增它。
    // 跨域异步回包在发起时冻结 epoch，入口校验未变才处理，避免旧账号迟到
    // 回包覆盖新会话数据（乘车人、保活、STUN 等）。
    quint64 sessionEpoch() const { return m_sessionEpoch.value(); }

    // 车站名称缓存文件路径（原先是 net/common/endpoints.h 里依赖隐式局部变量 station_version 的宏）
    QString stationNameFilePath() const;

    // 这里只放跨会话/跨流程的共享数据：车站码表、乘车人名册、登录令牌。
    // 每轮的提交草稿、服务端令牌与候补累积数据已分别归 orderContext /
    // candidateContext 所有（见 core/orderflow/flow_context.h），不再在此并存。
    //
    // 生产者/消费者契约（评审 M5）：这些字段全部只由网络线程访问，
    //   staCode / stationVersion —— 登录与查票侧写入，查票侧读取；
    //   passenger / djPassenger —— 查票侧解析乘车人时写入，下单侧取用；
    //   apptk / uamtk —— 登录侧写入，下单侧读取（已经有访问器）。
    // 字段本身不跨线程，但跨域时序是隐式的：写入域见上面的注释，
    // 调用方不要从 GUI 线程直接碰这些字段。
    const QHash<QString, QString> &stationCodes() const { return staCode; }
    QHash<QString, QString> &mutableStationCodes() { return staCode; }
    const QString &stationCodeVersion() const { return stationVersion; }
    QString &mutableStationCodeVersion() { return stationVersion; }
    const QVector<PassengerInfo> &passengers() const { return passenger; }
    QVector<PassengerInfo> &mutablePassengers() { return passenger; }
    const QVector<PassengerInfo> &djPassengers() const { return djPassenger; }
    QVector<PassengerInfo> &mutableDjPassengers() { return djPassenger; }

private:
    QHash<QString, QString> staCode;
    QString stationVersion;
    QVector<PassengerInfo> passenger;
    QVector<PassengerInfo> djPassenger;
    QString apptk;
    QString uamtk;
    // R2-P1-10：会话代次，仅网络线程访问；clearSessionState 时递增。
    core::flow::Epoch m_sessionEpoch;
};

#endif // APP_DATA_SESSIONDATA_H
