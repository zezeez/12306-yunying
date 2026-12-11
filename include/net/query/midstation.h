#ifndef MIDSTATION_H
#define MIDSTATION_H

#include <QMap>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <functional>

#include "net/common/protocolclient.h"
#include "net/common/presentationmessages.h"
#include "core/domain/train_identify_key.h"

class QNetworkReply;
class SessionData;
namespace net { class QueryProtocolState; }

struct MidStationNotification {
    QString title;
    QString message;
    QString icon;
    QString url;
};

// 一次中间站查询的输入。组合根把界面选择打包成这个值传给执行者，
// 执行者不反过来认识界面或查票域。
struct MidStationSelection {
    // 要查的车次：结构化身份。
    // 以前这里传的是拼出来的描述串，执行者再按空格切开、把"(" 去掉才能
    // 还原出车次号与两个站名——展示格式一变就还原错。现在直接给字段。
    QList<core::TrainIdentifyKey> trains;
    QMap<QString, QString> trainNoMap;
    QList<QString> seatTypes;
    int passengerCount = 0;
};

// 中间站（站票）查询的唯一执行者。
//
// 以前这里有三层包装：MidTrainQuery → MidStationQuery → MidStation，每层都带一份
// init/start/stop/clear/isEmpty/complete/pause 与 selectedSeatTypes/passengerCount；
// MidStationQuery 靠 MidTrainQuery* owner 反向指针拿 leftTicketUrl / frozenTrain，
// 而 MidTrainQuery 又公开 session()/protocolState() 把共享状态的所有权暴露出去。
//
// 现在三层合成一个类：共享状态用引用显式注入，轮次数据只有一份，
// 对外只有 start / stop / isComplete 三个方法。
class MidTrainQuery : public QObject, public net::ProtocolClient
{
    Q_OBJECT
public:
    using PublishNotification = std::function<void(const QString &, const QString &,
                                                   const QString &, const QString &)>;
    // 通知正文的措辞由 app 层注入：net 只描述查到了什么（net::MidStationNotice），
    // 句子与 HTML 标记由 app 拼（app::midStationMessage）。
    using FormatNotice = std::function<QString(const net::MidStationNotice &)>;

    MidTrainQuery(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                  SessionData &session, net::QueryProtocolState &state,
                  PublishNotification publishNotification,
                  FormatNotice formatNotice = {});
    ~MidTrainQuery() override;

    // 配置并启动：旧版的 clear() / initTrain() / start() 三步收进一次调用，
    // 调用方不再需要判断「上一轮有没有残留」。
    void start(const MidStationSelection &selection);
    void stop();
    bool isComplete() const { return m_complete; }

private:
    // 网络线程入口护栏：对象在哪个线程构造，start/stop 就只能在那个线程执行。
    // 这里直接持有值成员 QTimer（不是 NetworkStack 投递后转调），必须在入口
    // 自行拒绝跨线程调用，release 下也有运行时判定（与 QueryTicket 等同一口径）。
    bool requireNetworkThread(const char *entry) const;

    void queryTimeout();
    int queryTrain(const core::TrainIdentifyKey &trainKey);
    // P1-7：回包按值携带请求时的身份与代次；迟到回包（代次不符）直接丢弃，
    // 不再读共享 m_currentTrain / m_currentStation 解释，避免站序错配。
    void queryTrainStopStationReply(QNetworkReply *reply,
                                    core::TrainIdentifyKey trainKey, quint64 generation);
    int onStopStationReply(const QVariantMap &data, const core::TrainIdentifyKey &trainKey);

    int initStations(const QString &trainCode, const QVector<QString> &stations,
                     const QString &midName, const QString &midCode);
    void queryStationTicket();
    void queryStationTicketReply(QNetworkReply *reply,
                                 QPair<QString, QString> station, quint64 generation);
    int onStationTicketReply(const QVariantMap &data, MidStationNotification &notification,
                             const QPair<QString, QString> &station);

    // 一轮开始的整体替换：车次队列、车站队列与完成标记一起归零。
    void reset();
    // P1-7：每轮递增代次；回包按值校验，stop/reset 后迟到回包被丢弃。
    quint64 m_generation = 0;
    // P1-7：每类请求单飞——上一拍未回包则跳过本拍，避免回包按共享状态错配。
    bool m_trainInFlight = false;
    bool m_stationInFlight = false;

    SessionData &m_session;
    net::QueryProtocolState &m_state;
    PublishNotification m_publishNotification;
    FormatNotice m_formatNotice;

    // 车次层
    QQueue<core::TrainIdentifyKey> m_pendingTrains;
    core::TrainIdentifyKey m_currentTrain;
    QMap<QString, QString> m_trainNoMap;
    QList<QString> m_seatTypes;
    int m_passengerCount = 0;

    // 车站层（原 MidStation 的全部状态）
    QVector<QString> m_stations;
    QQueue<QPair<QString, QString>> m_pendingStations;
    QString m_midStation;
    QString m_midName;
    int m_midPos = -1;
    QString m_currentTrainCode;
    QPair<QString, QString> m_currentStation;

    bool m_pause = false;
    bool m_complete = false;
    QTimer m_timer;
};

#endif // MIDSTATION_H
