#ifndef CORE_NET_REQUEST_PARAMS_H
#define CORE_NET_REQUEST_PARAMS_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace core {

// 表单参数值的"编码状态"标注。
//
// 12306 的表单体是 `application/x-www-form-urlencoded`，值的编码责任必须在某处
// 收口。这里收在 put() 上：普通值由构建器做百分号编码，只有那些**已经编码过**
// 或**含协议分隔符**的结构串才用 Encoded 绕过编码。
//
//   * put(key, QString)      —— 普通值（站名、用户名、日期、token、订单号）。
//                               构建器负责百分号编码；含 '&' '=' ' ' '+' 的值
//                               不会再破坏表单体。
//   * put(key, Encoded(str)) —— 原样输出。仅用于两种情况：
//                               (a) 调用方已经做过百分号编码；
//                               (b) passengerTicketStr / secretList / plans 这类
//                                   结构串——它们用 ',' '_' '#' '|' 分隔字段，
//                                   整体再编码会把这些分隔符变成 %2C/%5F/%23，
//                                   服务端解出来就对不上了。
//
// 误用 Encoded 会把未编码的中文原名直接写进表单体，误用普通 put() 会把结构串的
// 分隔符编码掉；两种错都在评审时看得见，而不是靠记性。
struct Encoded
{
    QString value;
    explicit Encoded(const QString &alreadyEncoded) : value(alreadyEncoded) {}
};

class RequestParams
{
public:
    // 普通值：构建器编码后进入表单体。
    void put(const QString &key, const QString &value);

    // 已编码值/结构串：原样进入表单体。
    void put(const QString &key, const Encoded &value);

    // 完整、已收尾的表单体：不含尾随 '&'，每次调用重新拼装，不存在"忘了 finish()"
    // 的中间态。旧接口的 get()+finish() 之所以要删掉，就是因为它允许把未收尾的
    // 缓冲区发出去。
    QString toString() const;
    QByteArray toUtf8() const;

    // 兼容入口：等价于 toString()。保留名字只为减少既有调用点的改动，
    // 新代码请用 toString()/toUtf8()。
    QString get() const;

    // 只返回参数名，顺序与 put() 一致。日志里打请求时用它，避免把参数值
    //（乘车人证件号等）写进 stderr。
    QStringList keys() const;
    int count() const;
    bool isEmpty() const;

    // 把一个普通值转成表单体里的写法。Encoded 路径不走这里。
    static QString encodeValue(const QString &value);

private:
    struct Pair
    {
        QString key;
        QString value; // 已经是表单体里的最终写法
    };

    QVector<Pair> pairs;
};

}

#endif // CORE_NET_REQUEST_PARAMS_H
