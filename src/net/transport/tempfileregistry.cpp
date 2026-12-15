#include "net/transport/tempfileregistry.h"

#include <QDateTime>
#include <QTemporaryFile>

namespace net {

TempFileRegistry::~TempFileRegistry()
{
    clear();
}

void TempFileRegistry::add(QTemporaryFile *file, int timeoutMs)
{
    if (file == nullptr) {
        return;
    }
    // 惰性清扫：每次登记新文件时顺手回收已到期的旧文件。不需要定时器，
    // 也不引入线程亲和性——长会话里只要持续有支付页打开，登记表就有界。
    sweep();
    const qint64 deadline = timeoutMs > 0
                                ? QDateTime::currentMSecsSinceEpoch()
                                      + static_cast<qint64>(timeoutMs)
                                : 0;
    m_files.append(Entry{file, deadline});
}

void TempFileRegistry::sweep()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_files.begin(); it != m_files.end();) {
        if (it->deadlineMs != 0 && it->deadlineMs <= now) {
            // PAY-L1：Windows 上浏览器/杀软占用可能让删除失败。先显式 remove()
            // 并检查结果：失败就保留条目等下次重试，不能抹掉登记让残文件永久遗留。
            if (!it->file->remove()) {
                ++it;
                continue;
            }
            delete it->file;
            it = m_files.erase(it);
        } else {
            ++it;
        }
    }
}

void TempFileRegistry::clear()
{
    for (const Entry &entry : m_files) {
        delete entry.file;
    }
    m_files.clear();
}

} // namespace net
