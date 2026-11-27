#ifndef CORE_NET_REQUEST_PARAMS_H
#define CORE_NET_REQUEST_PARAMS_H

#include <QString>

namespace core {

class RequestParams
{
public:
    void put(const QString &key, const QString &value);
    const QString &get() const;
    void finish();
    bool isEmpty() const;

private:
    QString data;
};

}

#endif // CORE_NET_REQUEST_PARAMS_H
