#ifndef NET_LIMITEDFILEWRITER_H
#define NET_LIMITEDFILEWRITER_H

#include <QFile>
#include <QIODevice>
#include <QString>

namespace net {

// 带上限的落盘设备：把网络响应体直接写进文件。
//
// 旧的下载路径把整个更新包 readAll 进内存：峰值是包大小的两倍，而且没有任何
// 上限——异常服务端能让客户端把内存吃光。这个设备把数据直接写进文件，
// 写入量一旦超过上限就中止传输（writeData 返回 -1，调用方随即中止这次下载）。
//
// 文件是懒打开的：只有真正写入第一个字节时才创建。
//   * 3xx 响应体、错误页不是下载物，不该在磁盘上留下空文件；
//   * 重定向会被重放成第二个请求，两个 writer 不会同时打开同一个路径。
class LimitedFileWriter : public QIODevice
{
public:
    // maxBytes <= 0 表示不限（仅用于测试或内部复用）。
    // parent 传 QNetworkReply：reply 析构时设备一起销毁，
    // 不会出现"reply 还在、设备已经被删"的悬空。
    explicit LimitedFileWriter(const QString &filePath, qint64 maxBytes,
                               QObject *parent = nullptr);
    ~LimitedFileWriter() override;

    // 落盘前的可行性检查：目标目录必须存在且可写。
    // 真正打开文件推迟到第一次写入，这样"响应体不是下载物"时磁盘上不会留下空文件。
    bool openForWrite();

    // 是否因为超过上限而中止。
    bool limitExceeded() const { return m_limitExceeded; }

    // 已经写入的字节数。
    qint64 writtenBytes() const { return m_written; }

    // 刷盘并关闭底层文件：调用方随后可以直接按路径读这个文件。
    void closeFile();

    QString filePath() const { return m_filePath; }

protected:
    qint64 readData(char *, qint64) override { return -1; }
    qint64 writeData(const char *data, qint64 len) override;

private:
    // 真正打开目标文件（截断）。失败返回 false。
    bool openFile();

    QFile m_file;
    QString m_filePath;
    qint64 m_maxBytes = 0;
    qint64 m_written = 0;
    bool m_limitExceeded = false;
    bool m_openFailed = false;
};

} // namespace net

#endif // NET_LIMITEDFILEWRITER_H
