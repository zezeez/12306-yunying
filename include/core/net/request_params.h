#ifndef CORE_NET_REQUEST_PARAMS_H
#define CORE_NET_REQUEST_PARAMS_H

#include <QString>
#include <QStringList>

namespace core {

class RequestParams
{
public:
    void put(const QString &key, const QString &value);
    const QString &get() const;
    void finish();
    // 只返回参数名，顺序与 put() 一致。日志里打请求时用它，避免把参数值
    //（乘车人证件号等）写进 stderr。
    QStringList keys() const;
    bool isEmpty() const;

private:
    QString data;
    bool finished = false;
};

}

#endif // CORE_NET_REQUEST_PARAMS_H
