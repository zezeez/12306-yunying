#include "core/net/request_params.h"

void core::RequestParams::put(const QString &key, const QString &value)
{
    pairs.append(Pair{key, value, false});
}

void core::RequestParams::put(const QString &key, const Encoded &value)
{
    pairs.append(Pair{key, value.value, true});
}

QString core::RequestParams::toString() const
{
    // 一次拼装出最终结果：长度按已知片段数预估，避免反复 realloc。
    QString result;
    result.reserve(pairs.size() * 16);
    bool first = true;
    for (const Pair &pair : pairs) {
        if (!first) {
            result.append(QLatin1Char('&'));
        }
        first = false;
        result.append(pair.key);
        result.append(QLatin1Char('='));
        result.append(pair.value);
    }
    return result;
}

QByteArray core::RequestParams::toUtf8() const
{
    return toString().toUtf8();
}

QString core::RequestParams::get() const
{
    return toString();
}

QStringList core::RequestParams::keys() const
{
    QStringList result;
    result.reserve(pairs.size());
    for (const Pair &pair : pairs) {
        result.append(pair.key);
    }
    return result;
}

int core::RequestParams::count() const
{
    return pairs.size();
}

bool core::RequestParams::isEmpty() const
{
    return pairs.isEmpty();
}
