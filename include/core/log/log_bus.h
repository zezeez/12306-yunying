#ifndef CORE_LOG_LOG_BUS_H
#define CORE_LOG_LOG_BUS_H

#include <QDateTime>
#include <QDebug>
#include <QObject>
#include <QString>
#include <QVector>

#include <QMutex>

namespace core {

// 日志行：把若干片段拼成一行，一次性交给 LogBus。
//
// "日志只有一个出口"是不变量，但"只有一个出口"不等于"只能有一种写法"。
// 这个小工具让调用点保持 `<<` 的手感：
//
//     logMessage(core::logLine() << "public ip: " << publicIp);
//
// 用 QDebug 拼，格式与原来的 qDebug 完全一致；区别只是它不再自己往 stderr 写，
// 而是把结果交给 LogBus——界面日志栏是用户唯一能看见的地方，
// 而 release 构建里 qDebug 是被编译掉的（QT_NO_DEBUG_OUTPUT）。
class LogLine
{
public:
    LogLine() = default;
    ~LogLine() = default;
    // 一行日志只往一个出口写一次：拷贝它没有意义，也不该发生。
    LogLine(const LogLine &) = delete;
    LogLine &operator=(const LogLine &) = delete;

    template <typename T>
    LogLine &operator<<(const T &value)
    {
        QDebug debug(&m_text);
        debug.noquote() << value;
        return *this;
    }

    // 交给 LogBus 的是拼好的整行。
    operator QString() const { return m_text; }
    QString text() const { return m_text; }

private:
    QString m_text;
};

// 建一行日志：core::logLine() << a << b << c
inline LogLine logLine()
{
    return LogLine();
}

// 全局唯一的日志通道，放在 core：net 与 app 都只依赖它，谁都不用再各自声明
// logMessage 信号。产生日志的模块调 post()，界面在这里连一次即可。
//
// 时间戳必须在 post()（生产端、通常在网络线程）取，不能等界面收到信号再取：
// 跨线程 QueuedConnection 会排队，UI 正忙时多条日志挤在同一时刻被处理，
// 若用接收时刻当时间，显示的间隔就不反映真实发生顺序（曾出现 0.1ms/2ms 假间隔）。
class LogBus : public QObject
{
    Q_OBJECT

public:
    // L48：结构化日志级别，让“只看错误”按级别过滤而不是猜中文关键词。
    static constexpr int LevelInfo = 0;
    static constexpr int LevelWarning = 1;
    static constexpr int LevelError = 2;

    explicit LogBus(QObject *parent = nullptr);
    void post(const QString &message, int level = LevelInfo);

    // R2-P1-14：界面订阅者接上后调用，按序回放启动早期（无接收者时）暂存的
    // 日志。回放保留生产端时间戳；缓冲区上限见实现，超出丢弃最旧的。
    void flushBuffered();

signals:
    void messageLogged(const QDateTime &timestamp, const QString &message, int level);

private:
    struct Entry {
        QDateTime timestamp;
        QString message;
        int level = LevelInfo;
    };
    // 无接收者时暂存；post 可来自网络线程，缓冲受 mutex 保护。
    QMutex m_bufferMutex;
    QVector<Entry> m_buffer;
    // flushBuffered() 调用后置位，表示界面已订阅；之后 post 直接 emit。
    bool m_flushed = false;
};

}

#endif // CORE_LOG_LOG_BUS_H
