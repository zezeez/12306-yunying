#ifndef NET_NETEVENTS_H
#define NET_NETEVENTS_H

#include "net/nettypes.h"
#include <QObject>
#include <QString>
#include <QVector>

class QTimer;

// 跨域事件总线：消息框、连接质量、登录失效、抢票/音乐开关、订单提醒等
// 不属于任何单一业务域的对外信号集中在这里，NetHelper 只持有它并转交。
// 统计计数也一并放在这里，避免 NetHelper 为「计数 + 广播」再背负一套状态。
class NetEvents : public QObject
{
    Q_OBJECT
public:
    explicit NetEvents(QObject *parent = nullptr);
    ~NetEvents();

    void inc(enum NETHELPERSTAT stat);
    const QVector<int> &sample() const { return sample_; }

signals:
    void messageBoxRequested(int type, const QString &title, const QString &message);
    void statisticsUpdated(const QVector<int> &values);
    void delayUpdated(int milliseconds);
    void networkQualityUpdated(int milliseconds);
    void loginExpired();
    void loginServerLocationChanged(const QString &ip, const QString &location);
    void statusMessageRequested(const QString &message);
    void stationNamesReceived(const QByteArray &data);
    void grabToggleRequested();
    void musicToggleRequested();
    void mailRequested(const QString &content);
    void wxNotifyRequested(const QString &message);
    void midStationNotificationRequested(const QString &title, const QString &message,
                                         const QString &icon, const QString &url);
    void candidateDialogCloseRequested();
    // 冻结车次集合变化：界面据此维护本地集合，不再跨线程读 FrozenTrain。
    void frozenTrainChanged(const QString &trainDesc, bool frozen);
#ifdef HAS_CDN
    void cdnAvailabilityUpdated(int count);
#endif

private:
    QVector<int> sample_;
    QVector<QVector<int>> snapshot_;
    QTimer *snapTimer = nullptr;
};

#endif // NET_NETEVENTS_H
