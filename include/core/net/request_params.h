#ifndef CORE_NET_REQUEST_PARAMS_H
#define CORE_NET_REQUEST_PARAMS_H

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace core {

// 表单参数值的"编码状态"标注。
//
// 12306 的表单体是 `application/x-www-form-urlencoded`，但字段的编码责任分散在
// 协议调用点上：有的字段（用户名、口令、支付报文、公告文案）是调用方先做百分号
// 编码再塞进来的，有的是结构串（passengerTicketStr、leftTicketStr、plans）本身
// 就带 ',' '_' '@' 这类在该协议里有语法含义的字符，不能再编码一次。
//
// 用两个不可互换的类型把这件事变成显式声明：
//   * 直接传 QString        = Raw，按原样进入表单体；
//   * 包一层 Encoded        = 调用方已经做过百分号编码，序列化时原样输出。
// 这样"这个值到底编码过没有"在调用点上看得见，误标只会把 '%23' 变成 '%2523'
// 或反过来，评审时一眼能发现，而不是靠记性。
struct Encoded
{
    QString value;
    explicit Encoded(const QString &encoded) : value(encoded) {}
};

class RequestParams
{
public:
    // 按原样进入表单体（Raw）。值的百分号编码由调用方负责；结构串（含协议分隔符）
    // 必须走这条路径。
    void put(const QString &key, const QString &value);

    // 调用方已经做过百分号编码（Encoded）。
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

private:
    struct Pair
    {
        QString key;
        QString value;
        bool encoded;
    };

    QVector<Pair> pairs;
};

}

#endif // CORE_NET_REQUEST_PARAMS_H
