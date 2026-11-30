#include "core/net/request_params.h"
#include "core/domain/literals.h"


void core::RequestParams::put(const QString &key, const QString &value)
{
    data.append(_("%1=%2&").arg(key, value));
    // 追加新参数后需要重新收尾。
    finished = false;
}

const QString &core::RequestParams::get() const
{
    return data;
}

void core::RequestParams::finish()
{
    // 幂等：重复调用只截掉一次分隔符。旧实现每次无条件砍一个字符，
    // 第二次调用会把最后一个参数的值吃掉（a=1&b=2 → a=1&b=）。
    if (finished) {
        return;
    }
    finished = true;
    if (data.endsWith(QLatin1Char('&'))) {
        data.chop(1);
    }
}

QStringList core::RequestParams::keys() const
{
    QStringList result;
    const QStringList pairs = data.split(QLatin1Char('&'), Qt::SkipEmptyParts);
    for (const QString &pair : pairs) {
        const int eq = pair.indexOf(QLatin1Char('='));
        result.append(eq >= 0 ? pair.left(eq) : pair);
    }
    return result;
}

bool core::RequestParams::isEmpty() const
{
    return data.isEmpty();
}
