#include "net/transport/tempfileregistry.h"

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
    m_files.append(qMakePair(file, timeoutMs));
}

void TempFileRegistry::clear()
{
    for (const QPair<QTemporaryFile *, int> &entry : m_files) {
        delete entry.first;
    }
    m_files.clear();
}

} // namespace net
