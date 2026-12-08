#ifndef NET_TEMPFILEREGISTRY_H
#define NET_TEMPFILEREGISTRY_H

#include <QList>
#include <QtGlobal>

class QTemporaryFile;

namespace net {

// 支付页与支撑域共用的临时文件登记表。
//
// 原先这段逻辑挂在 SupportClient 上（`addTempFile` + 析构里逐个 delete），于是
// PayClient 必须拿到 SupportClient 的具体对象才能登记临时文件——两域之间因此
// 多了一条反向依赖。抽成独立的小对象后，两边各自注入它，谁也不认识谁。
class TempFileRegistry
{
public:
    TempFileRegistry() = default;
    ~TempFileRegistry();

    TempFileRegistry(const TempFileRegistry &) = delete;
    TempFileRegistry &operator=(const TempFileRegistry &) = delete;

    // 把临时文件的所有权交给本表；超过 timeoutMs 后在下次 add()/sweep() 时
    // 惰性释放。timeoutMs <= 0 表示只由 clear()/析构释放（长期持有）。
    void add(QTemporaryFile *file, int timeoutMs);

    // 立即清掉所有已到期的文件。无事件循环、无线程亲和性要求，
    // 可在任意线程直接调用（调用方需保证不同时与 add/clear 竞态，当前
    // 全部由 PayClient 所在的网络线程串行调用）。
    void sweep();

    void clear();

private:
    struct Entry {
        QTemporaryFile *file = nullptr;
        // 到期时刻（QDateTime::currentMSecsSinceEpoch）；0 表示长期持有。
        qint64 deadlineMs = 0;
    };
    QList<Entry> m_files;
};

} // namespace net

#endif // NET_TEMPFILEREGISTRY_H
