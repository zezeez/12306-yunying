#ifndef NET_TEMPFILEREGISTRY_H
#define NET_TEMPFILEREGISTRY_H

#include <QList>
#include <QPair>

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

    // 把临时文件的所有权交给本表，进程退出或 clear() 时统一删除。
    void add(QTemporaryFile *file, int timeoutMs);

    void clear();

private:
    QList<QPair<QTemporaryFile *, int>> m_files;
};

} // namespace net

#endif // NET_TEMPFILEREGISTRY_H
