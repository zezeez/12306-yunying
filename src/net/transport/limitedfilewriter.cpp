#include "net/transport/limitedfilewriter.h"

#include <QFileInfo>

namespace net {

LimitedFileWriter::LimitedFileWriter(const QString &filePath, qint64 maxBytes, QObject *parent)
    : QIODevice(parent)
    , m_filePath(filePath)
    , m_maxBytes(maxBytes)
{
    // QFile 默认是"无文件名"的：不设它，open() 会直接失败
    // （QFSFileEngine::open: No file name specified）。
    m_file.setFileName(filePath);
}

LimitedFileWriter::~LimitedFileWriter()
{
    if (m_file.isOpen()) {
        m_file.close();
    }
}

bool LimitedFileWriter::openForWrite()
{
    // 只做检查，不真的创建文件：目标目录不存在或不可写时，下载之前就该失败，
    // 而不是等传完几百 MB 才发现落不下去。
    const QFileInfo info(m_filePath);
    const QFileInfo dir(info.absolutePath());
    if (!dir.exists() || !dir.isWritable()) {
        m_openFailed = true;
        return false;
    }
    setOpenMode(QIODevice::WriteOnly);
    return true;
}

bool LimitedFileWriter::openFile()
{
    if (m_file.isOpen()) {
        return true;
    }
    if (m_openFailed) {
        return false;
    }
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_openFailed = true;
        return false;
    }
    return true;
}

void LimitedFileWriter::closeFile()
{
    if (m_file.isOpen()) {
        m_file.flush();
        m_file.close();
    }
}

qint64 LimitedFileWriter::writeData(const char *data, qint64 len)
{
    if (m_maxBytes > 0 && m_written + len > m_maxBytes) {
        // 超限：返回 -1，让调用方中止这次下载。
        // 半截文件由调用方按路径删掉。
        m_limitExceeded = true;
        return -1;
    }
    // 第一次写入才真正创建文件。
    if (!openFile()) {
        return -1;
    }
    const qint64 written = m_file.write(data, len);
    if (written > 0) {
        m_written += written;
    }
    return written;
}

} // namespace net
