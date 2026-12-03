#ifndef MIDSTATION_H
#define MIDSTATION_H
#include <QVector>
#include <QString>
#include <QQueue>
#include <QTimer>
#include <QObject>
#include <QStringList>
#include <QMap>

#include <functional>

#include "net/common/protocolclient.h"

class QNetworkReply;
class SessionData;
namespace net { class QueryProtocolState; }

struct MidStationNotification {
    QString title;
    QString message;
    QString icon;
    QString url;
};

class MidTrainQuery;

// 中间站的「站票」查询：从起点到中途站逐站查余票，命中就发一条通知。
//
// 以前它通过 owner->query()->queryStationTicket() 让查票域替它发请求，查票域收
// 到回包再回调它的 queryMidStationReply()，两个域因此互为回调。现在它自己持有
// 传输层、自己发请求、自己处理回包，环就断了。
class MidStation
{
public:
    explicit MidStation();
    ~MidStation();

    int initStations(const QString &trainCode, const QVector<QString> &stations, const QString &mid);
    QPair<QString, QString> nextStation()
    {
        if (pendingQueryStationQue.isEmpty()) {
            return QPair<QString, QString>
                (QPair<QString, QString>(QString(), QString()));
        }

        return QPair<QString, QString>
            (pendingQueryStationQue.dequeue());
    }
    const QVector<QString> &stationsCode() const
    {
        return midStationVec;
    }
    QString midCode() const
    {
        return midStation;
    }
    int midCodePos() const
    {
        return this->midPos;
    }
    bool isEmpty() const
    {
        return pendingQueryStationQue.isEmpty();
    }
    void clear()
    {
        midStationVec.clear();
        pendingQueryStationQue.clear();
        trainCode.clear();
    }

private:

    QVector<QString> midStationVec;
    QQueue<QPair<QString, QString>> pendingQueryStationQue;
    QString midStation;
    int midPos = -1;
    QString trainCode;
};

// 站票查询曾经靠 owner->query()->queryStationTicket() 让查票域代发请求，
// 收包再由查票域回调回来，两个域互相回调。现在它继承 net::ProtocolClient，
// 自己持有传输层/事件/日志，查询环因此断开。
class MidStationQuery : public net::ProtocolClient
{
public:
    MidStationQuery(MidTrainQuery *host, HttpTransport &http, NetMetrics &metrics,
                    core::LogBus &log,
                    std::function<void(const QString &, const QString &,
                                       const QString &, const QString &)> publishNotification);
    ~MidStationQuery();

    int initStations(const QString &trainCode, const QVector<QString> &stations,
                     const QString &midName, const QString &midCode,
                     const QList<QString> &selectedSeatTypes, int passengerCount)
    {
        this->midName = midName;
        currentTrainCode = trainCode;
        this->selectedSeatTypes = selectedSeatTypes;
        this->passengerCount = passengerCount;
        return midStation.initStations(trainCode, stations, midCode);
    }
    int query();
    int queryReply(const QVariantMap &data, MidStationNotification &notification);
    void start()
    {
        pause = false;
        query();
    }
    void stop()
    {
        pause = true;
    }
    bool isStart() const
    {
        return !pause;
    }
    bool isComplete() const
    {
        return complete;
    }
    bool isEmpty() const
    {
        return midStation.isEmpty();
    }
    void clear()
    {
        midStation.clear();
        currentStation.first.clear();
        currentStation.second.clear();
        currentTrainCode.clear();
        complete = false;
    }

private:
    void queryStationTicketReply(QNetworkReply *reply);

    MidTrainQuery *owner = nullptr;
    std::function<void(const QString &, const QString &,
                       const QString &, const QString &)> m_publishNotification;
    MidStation midStation;
    QPair<QString, QString> currentStation;
    QString currentTrainCode;
    QString midName;
    QList<QString> selectedSeatTypes;
    int passengerCount = 0;
    bool pause = false;
    bool complete = false;
};

class MidTrainQuery : public QObject, public net::ProtocolClient
{
    Q_OBJECT
public:
    MidTrainQuery(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                  SessionData &session, net::QueryProtocolState &state,
                  std::function<void(const QString &, const QString &,
                                     const QString &, const QString &)> publishNotification);
    ~MidTrainQuery();
    int initTrain(const QList<QString> &selectedTrains,
                  const QMap<QString, QString> &trainNoMap,
                  const QList<QString> &selectedSeatTypes, int passengerCount);
    int initStations(const QString &trainCode, const QVector<QString> &stations,
                     const QString &midName, const QString &midCode)
    {
        return midStationQuery.initStations(trainCode, stations, midName, midCode,
                                            selectedSeatTypes, passengerCount);
    }
    void queryTimeout()
    {
        if (midStationQuery.isComplete()) {
            complete = true;
            t.stop();
            return;
        }
        if (!midStationQuery.isEmpty()) {
            midStationQuery.query();
            return;
        }

        if (pendingTrain.isEmpty()) {
            complete = true;
            t.stop();
            return;
        }
        complete = false;
        currentTrain = pendingTrain.dequeue();
        query(currentTrain);
    }
    int query(QStringList trainInfo);
    int queryReply(const QVariantMap &data);
    int queryMidStationReply(const QVariantMap &data, MidStationNotification &notification)
    {
        return midStationQuery.queryReply(data, notification);
    }
    void start()
    {
        pause = false;
        t.start();
    }
    void stop()
    {
        pause = true;
        t.stop();
    }
    bool isStart() const
    {
        return !pause;
    }
    bool isComplete() const
    {
        return complete;
    }
    bool isEmpty() const
    {
        if (!pendingTrain.isEmpty()) {
            return false;
        }
        return midStationQuery.isEmpty();
    }
    void clear()
    {
        midStationQuery.clear();
        pendingTrain.clear();
        currentTrain.clear();
        trainNoMap.clear();
        selectedSeatTypes.clear();
        passengerCount = 0;
        complete = false;
    }
    void setInterval(int v)
    {
        t.setInterval(v);
    }

    SessionData &session() const { return m_session; }
    net::QueryProtocolState &protocolState() const { return m_state; }

private:
    void queryTrainStopStationReply(QNetworkReply *reply);

    SessionData &m_session;
    net::QueryProtocolState &m_state;
    MidStationQuery midStationQuery;
    QQueue<QStringList> pendingTrain;
    QStringList currentTrain;
    QMap<QString, QString> trainNoMap;
    QList<QString> selectedSeatTypes;
    int passengerCount = 0;
    bool pause = false;
    bool complete = false;
    QTimer t;
};

#endif // MIDSTATION_H
