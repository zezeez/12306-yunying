#ifndef MIDSTATION_H
#define MIDSTATION_H
#include <QVector>
#include <QString>
#include <QQueue>
#include <QTimer>
#include <QObject>
#include <QStringList>
#include <QMap>

class NetHelper;

struct MidStationNotification {
    QString title;
    QString message;
    QString icon;
    QString url;
};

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

class MidStationQuery
{
public:
    explicit MidStationQuery();
    void setOwner(NetHelper *o) { owner = o; }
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
    NetHelper *owner = nullptr;
    MidStation midStation;
    QPair<QString, QString> currentStation;
    QString currentTrainCode;
    QString midName;
    QList<QString> selectedSeatTypes;
    int passengerCount = 0;
    bool pause = false;
    bool complete = false;
};

class MidTrainQuery : public QObject
{
    Q_OBJECT
public:
    explicit MidTrainQuery();
    // 由 NetHelper 在构造时注入，替代内部的 NetHelper::instance() 取用。
    void setOwner(NetHelper *o) { owner = o; midStationQuery.setOwner(o); }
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
private:
    NetHelper *owner = nullptr;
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
