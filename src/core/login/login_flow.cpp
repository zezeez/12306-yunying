#include "core/login/login_flow.h"

#include <QRegularExpression>
#include <QStringList>

#include "core/protocol/sm4key.h"
#include "lib/sm4/include/sm4.h"

namespace core::loginflow {

namespace {

// 与 PASSPORT_APPID 一致，但 core 不认识 net 的端点头。
constexpr QLatin1String kAppId("otn");

QString encodedLocalPassword(const QString &plainPassword)
{
    // JS 是把 '@'+密文 作为整体做 encodeURIComponent，'@' 也必须变成 %40。
    const QString cipher = sm4_encrypt_ecb(plainPassword, SM4_KEY_SECRET);
    const QByteArray wrapped = QByteArray("@") + cipher.toUtf8();
    return QString::fromLatin1(wrapped.toPercentEncoding().constData());
}

}  // namespace

LocalLoginReply parseLocalLoginReply(const QVariantMap &reply)
{
    LocalLoginReply result;
    result.accepted = reply.value(QStringLiteral("status")).toBool();
    if (!result.accepted) {
        return result;
    }

    const QVariantMap data = reply.value(QStringLiteral("data")).toMap();
    result.loginOk = data.value(QStringLiteral("loginCheck")).toString() == QLatin1String("Y");
    result.otherMessage = data.value(QStringLiteral("otherMsg")).toString();
    if (result.loginOk) {
        return result;
    }

    result.uamRequired = data.value(QStringLiteral("uamflag")).toString() == QLatin1String("1");
    result.notice = data.value(QStringLiteral("message")).toString();
    if (result.notice.isEmpty()) {
        const QStringList messages = reply.value(QStringLiteral("messages")).toStringList();
        if (!messages.isEmpty()) {
            result.notice = messages.first();
        }
    }
    result.refreshCaptcha = !result.uamRequired && result.notice.isEmpty();
    return result;
}

void fillLocalLoginParams(RequestParams &params, const QString &userName,
                          const QString &plainPassword)
{
    params.put(QStringLiteral("loginUserDTO.user_name"), userName);
    params.put(QStringLiteral("userDTO.password"),
               Encoded(encodedLocalPassword(plainPassword)));
}

void fillUamLoginParams(RequestParams &params, const QString &userName,
                        const QString &plainPassword)
{
    // N26：/passport/web/login 的密码必须与 JS 一致——'@' + SM4-ECB(明文) 后整体
    // 表单编码（jQuery 会把 '@' 变成 %40、把 base64 的 +/= 转义）。此前发的是明文，
    // 既不符合契约也永远拿不到 result_code==0。
    params.put(QStringLiteral("sessionId"), QString());
    params.put(QStringLiteral("sig"), QString());
    params.put(QStringLiteral("if_check_slide_passcode_token"), QString());
    params.put(QStringLiteral("scene"), QString());
    params.put(QStringLiteral("checkMode"), QString());
    params.put(QStringLiteral("randCode"), QString());
    params.put(QStringLiteral("username"), userName);
    params.put(QStringLiteral("password"), Encoded(encodedLocalPassword(plainPassword)));
    params.put(QStringLiteral("appid"), kAppId);
}

void fillSmsLoginParams(RequestParams &params, const QString &userName,
                        const QString &plainPassword, const QString &smsCode)
{
    params.put(QStringLiteral("sessionId"), QString());
    params.put(QStringLiteral("sig"), QString());
    params.put(QStringLiteral("if_check_slide_passcode_token"), QString());
    params.put(QStringLiteral("scene"), QString());
    params.put(QStringLiteral("checkMode"), QStringLiteral("0"));
    params.put(QStringLiteral("randCode"), smsCode);
    params.put(QStringLiteral("username"), userName);
    // N26：无论走本地 loginAysnSuggestKF 还是 UAM /passport/web/login，
    // JS 对密码都是 '@' + SM4-ECB(明文) 再整体表单编码，两条链路一致。
    params.put(QStringLiteral("password"), Encoded(encodedLocalPassword(plainPassword)));
    params.put(QStringLiteral("appid"), kAppId);
}

void fillWebLoginParams(RequestParams &params)
{
    params.put(QStringLiteral("_json_att"), QString());
}

bool isValidUserName(const QString &value)
{
    static const QRegularExpression userName(QStringLiteral("^[A-Za-z][A-Za-z0-9_]{0,29}$"));
    static const QRegularExpression mobile(QStringLiteral("^1[3-9][0-9]{9}$"));
    static const QRegularExpression email(
        QStringLiteral("^[^@\\s]+@[^@\\s]+\\.[^@\\s]+$"));
    return userName.match(value).hasMatch() || mobile.match(value).hasMatch() ||
           email.match(value).hasMatch();
}

bool isValidPassword(const QString &value)
{
    return value.size() >= 6;
}

}  // namespace core::loginflow
