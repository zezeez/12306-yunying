#ifndef CORE_LOG_LOG_BUS_H
#define CORE_LOG_LOG_BUS_H

#include <QObject>
#include <QString>

namespace core {

// 全局唯一的日志通道，放在 core：net 与 app 都只依赖它，谁都不用再各自声明
// logMessage 信号。产生日志的模块调 post()，界面在这里连一次即可。
class LogBus : public QObject
{
    Q_OBJECT

public:
    explicit LogBus(QObject *parent = nullptr);
    void post(const QString &message);

signals:
    void messageLogged(const QString &message);
};

}

#endif // CORE_LOG_LOG_BUS_H
