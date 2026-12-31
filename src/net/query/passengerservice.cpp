#include "net/query/passengerservice.h"

#include <QNetworkReply>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include "core/domain/literals.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/net_meta_types.h"
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

namespace net {

PassengerService::PassengerService(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                                   SessionData &session, SelectionProvider selectionPassengers,
                                   QObject *parent)
    : IPassengerService(parent)
    , net::ProtocolClient(http, metrics, log)
    , m_session(session)
    , m_selectionPassengers(std::move(selectionPassengers))
{
    net::registerNetMetaTypes();
}

bool PassengerService::requireNetworkThread(const char *entry) const
{
    return net::requireNetworkThread(this, entry, "PassengerService", logBus());
}

void PassengerService::getPassengerInfo()
{
    if (!requireNetworkThread("getPassengerInfo")) {
        return;
    }

    QUrl url(QStringLiteral(GETPASSENGERINFODTOS));
    ReqParam param;
    param.put(_("_json_att"), QString());
    // 与网页一致：拿到下单 token 后，取乘车人要带它；未下单前网页不带这个字段。
    // 令牌从订单流显式注入，不读共享暂存区。
    if (m_submitTokenProvider) {
        const QString token = m_submitTokenProvider();
        if (!token.isEmpty()) {
            param.put(_("REPEAT_SUBMIT_TOKEN"), token);
        }
    }

    // 按值冻结本轮会话代次并随闭包传入回包入口。logout/登录失效会
    // 让 clearSessionState 递增 epoch；后发请求不会覆盖先前在途请求的代次。
    const quint64 epoch = m_session.sessionEpoch();
    http().send(HttpRequest::post(url, param),
                [this, epoch](QNetworkReply *reply_) { getPassengerInfoReply(reply_, epoch); });
}

void PassengerService::getPassengerInfoReply(QNetworkReply *reply, quint64 epoch)
{
    // 旧会话的迟到回包不得覆盖新账号乘车人、不得误发 sessionExpired。
    if (epoch != m_session.sessionEpoch()) {
        return;
    }
    // 失败/超时/非 JSON 不得清空权威名册；只在会话失效或校验成功后替换。
    // 所有失败/空态都给界面一个可见事实与刷新终态，不再静默 return。
    auto fail = [this](const QString &message, core::FeedbackSeverity severity) {
        logMessage(message);
        emit passengerNotice(core::FeedbackMessage{message, severity, false});
        emit passengerRefreshFinished(false);
    };
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
    {
        fail(_("获取乘车人失败：") + replyCheck.detail, core::FeedbackSeverity::Error);
        return;
    }
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        fail(_("获取乘车人失败，status为false"), core::FeedbackSeverity::Error);
        return;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        fail(_("获取乘车人失败，数据为空"), core::FeedbackSeverity::Error);
        return;
    }
    bool isExist = data[QStringLiteral("isExist")].toBool();
    if (!isExist) {
        QString exMsg = data[_("exMsg")].toString();
        if (exMsg.isEmpty()) {
            exMsg = _("获取乘车人失败，请重新登录后再试");
        }
        bool noLogin = data[_("noLogin")].toBool();
        if (noLogin) {
            // 登录态已失效：只有这一个事实，同时清掉本会话名册。
            // 界面要不要收起乘车人窗口、要不要停抓票，由 app 层各自决定。
            m_session.clearPassengers();
            emit sessionExpired();
        }
        fail(_("获取乘车人失败，原因：%1").arg(exMsg),
             noLogin ? core::FeedbackSeverity::Warning : core::FeedbackSeverity::Error);
        return;
    }
    QVariantList list = data[QStringLiteral("normal_passengers")].toList();
    if (list.isEmpty()) {
        fail(_("乘车人列表为空，请确认账号下已添加乘车人"), core::FeedbackSeverity::Info);
        return;
    }

    const QList<PassengerInfo> selectedPassengers =
        m_selectionPassengers ? m_selectionPassengers() : QList<PassengerInfo>();
    // 先在局部容器构造完整新名册，校验全部通过后再一次性替换 SessionData；
    // 瞬时失败不会把权威名册清空而界面仍显示旧勾选。
    QVector<PassengerInfo> parsedPassengers;
    QVector<PassengerInfo> parsedDjPassengers;
    // 载荷是结构化 Passenger，不再是拼出来的展示串。界面按 operator== 判定
    // "同一人"（含证件号+票种），同名成人/学生是两条独立记录。
    QList<PassengerInfo> selectedPassengerItems;
    QList<PassengerInfo> unselectedPassengerItems;

    // selectedPassengers 来自界面选择快照（SelectionModel -> OrderFlowService），
    // 仅是本次会话的内存态，不持久化。按 Passenger::operator==（姓名+证件号+
    // 票种）判定归属，不再按展示串或姓名猜测身份。
    auto isSelectedPassenger = [&selectedPassengers](const PassengerInfo &pinfo) {
        return selectedPassengers.contains(pinfo);
    };

    foreach (auto i, list) {
        QVariantMap map = i.toMap();
        const PassengerInfo pinfo = m_session.setPassengerInfo(map);
        parsedPassengers.push_back(pinfo);

        if (isSelectedPassenger(pinfo)) {
            selectedPassengerItems.append(pinfo);
        } else {
            unselectedPassengerItems.append(pinfo);
        }
    }
    list = data[_("dj_passengers")].toList();
    if (!list.isEmpty()) {
        foreach (auto i, list) {
            QVariantMap map = i.toMap();
            const PassengerInfo pinfo = m_session.setPassengerInfo(map);
            // dj_passengers 仅留存会话数据，不进可选乘车人列表。下单/候补
            // 提交串与分析快照 allPassengers 只支持普通名册（selectedDjPassenger
            // 已是死字段），若让 dj 人员可选会在 SubmitFormatter 里被静默跳过，
            // 导致少买甚至整轮空转且无任何失败事实。
            parsedDjPassengers.push_back(pinfo);
        }
    }
    m_session.clearPassengers();
    m_session.mutablePassengers() = parsedPassengers;
    m_session.mutableDjPassengers() = parsedDjPassengers;
    emit passengerListsUpdated(selectedPassengerItems, unselectedPassengerItems);
    emit passengerRefreshFinished(true);
    QString message = data[QStringLiteral("notify_for_gat")].toString();
    if (!message.isEmpty()) {
        emit passengerNotice(core::FeedbackMessage{message, core::FeedbackSeverity::Info, false});
    }
}

} // namespace net
