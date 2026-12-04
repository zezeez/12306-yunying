#include "app/services/mailrequestregistry.h"

#include "core/domain/literals.h"
#include "lib/smtp/include/smtp.h"

#include <QTimer>

namespace app {

MailRequestRegistry::MailRequestRegistry(QObject *parent) : QObject(parent)
{
}

MailRequestRegistry::~MailRequestRegistry()
{
    // 在途的会话全部收尾：定时器停掉、连接断掉。
    // 会话与定时器都是本对象的子对象，析构时会一并删除。
    for (auto it = m_requests.constBegin(); it != m_requests.constEnd(); ++it) {
        if (it->timer) {
            it->timer->stop();
        }
        if (it->smtp) {
            it->smtp->disconnect();
        }
    }
    m_requests.clear();
}

quint64 MailRequestRegistry::begin(SimpleSmtpEmail *smtp, int timeoutMs)
{
    if (!smtp) {
        return 0;
    }
    const quint64 id = ++m_nextId;

    Request request;
    request.id = id;
    request.smtp = smtp;
    request.timer = new QTimer(this);
    request.timer->setSingleShot(true);
    request.timer->setInterval(timeoutMs > 0 ? timeoutMs : kMailTimeoutMs);

    // 超时与完成是同一条终止路径：只生效一次。
    connect(request.timer, &QTimer::timeout, this, [this, id]() {
        finish(id, false, _("请求超时"), QString());
    });

    m_requests.insert(id, request);
    // 超时从现在开始算：连接建立与 TLS 握手也算在里面。
    request.timer->start();
    return id;
}

bool MailRequestRegistry::finish(quint64 requestId, bool success, const QString &error,
                                  const QString &errorDetail)
{
    auto it = m_requests.find(requestId);
    if (it == m_requests.end()) {
        // 已经结束过了：超时之后才到的完成通知，或反过来。忽略。
        return false;
    }
    const Request request = it.value();
    m_requests.erase(it);

    if (request.timer) {
        // 先停计时器：它可能正排着超时回调。
        request.timer->stop();
        request.timer->deleteLater();
    }
    if (request.smtp) {
        // 会话到此结束：连接不该还开着。
        request.smtp->disconnect();
        request.smtp->deleteLater();
    }

    emit mailFinished(requestId, success, error, errorDetail);
    return true;
}

} // namespace app
