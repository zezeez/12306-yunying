#include "core/net/request_params.h"
#include "core/domain/literals.h"


void core::RequestParams::put(const QString &key, const QString &value)
{
    data.append(_("%1=%2&").arg(key, value));
}

const QString &core::RequestParams::get() const
{
    return data;
}

void core::RequestParams::finish()
{
    if (data.length()) {
        data.truncate(data.length() - 1);
    }
}

bool core::RequestParams::isEmpty() const
{
    return data.isEmpty();
}
