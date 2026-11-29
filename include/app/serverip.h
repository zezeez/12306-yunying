#ifdef HAS_CDN
#ifndef SERVERIP_H
#define SERVERIP_H
#include <QUdpSocket>
#include <QObject>
#include <QSet>
#include <QTimer>

class NetHelper;

class ServerIp : public QObject
{
    Q_OBJECT
public:
    void setOwner(NetHelper *o) { owner = o; }
    ServerIp(QObject *parent = nullptr);
    ~ServerIp();
    void setupUdp();
    void destoryUdp();
    void socketStateChanged(QAbstractSocket::SocketState state);
    void dnsAnswer(const QString hostName);
    void recvDnsAnswer();
signals:
    void loginServerFound(const QString &ip, const QString &location);
private:
    NetHelper *owner = nullptr;
    QUdpSocket *udp;
    QSet<QString> serverIp;
    QTimer recycleTimer;
};

#endif // SERVERIP_H
#endif
