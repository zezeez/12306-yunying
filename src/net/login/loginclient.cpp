#include "net/login/loginclient.h"
#include "net/transport/httptransport.h"
#include "net/query/queryprotocolstate.h"
#include "core/domain/literals.h"
#include "core/protocol/sm4key.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "core/session/loginconf.h"
#include "core/orderflow/orderflow.h"
#include "core/protocol/request_params.h"
#include "lib/sm4/include/sm4.h"

#include <QTimer>
#include <QUrl>
#include "net/transport/httptransport.h"

using net::http::HttpRequest;

using namespace core::orderflow;

namespace {
// 扫码取码失败的最多重试次数；配合 1s 递增退避，避免无上限地立刻重发。
constexpr int kMaxQrCodeRetries = 3;
}

LoginClient::LoginClient(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                         SessionData &session, net::QueryProtocolState &state)
    : ILoginService()
    , net::ProtocolClient(http, metrics, log)
    , m_session(session)
    , m_state(state)
{
    // 保活定时器是登录域自己的东西：5 分钟一次 initMy12306Api，探测登录态是否还在。
    m_keepLoginTimer.setInterval(5 * 60 * 1000);
    QObject::connect(&m_keepLoginTimer, &QTimer::timeout, this, &LoginClient::keepLogin);

    // 这两个类型要跨线程送到界面线程：排队连接必须先注册过，
    // 否则信号会被静默丢弃（连接建立成功、槽却永远不响）。
    qRegisterMetaType<core::LoginStage>("core::LoginStage");
    qRegisterMetaType<core::QrCodePayload>("core::QrCodePayload");
}

void LoginClient::initLoginCookie()
{
    QUrl url = QStringLiteral(INITLOGINCOOKIE);

    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { initLoginCookieReply(reply_); });
}

void LoginClient::initLoginCookieReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk())
        return;
}

void LoginClient::getLoginConf()
{
    ReqParam param;
    QUrl url = QStringLiteral(LOGINCONFURL);

    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { getLoginConfReply(reply_); });
}

void LoginClient::getLoginConfReply(QNetworkReply *reply)
{
    LoginConf &lconf = LoginConf::instance();
    QVariantMap response;

    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);

    if (!replyCheck.isOk())
        return;

    QVariantMap dataMap = response[_("data")].toMap();
    if (dataMap.isEmpty())
        return;
    QString value = dataMap[_("is_uam_login")].toString();
    //data.
    //QString value = data[_("is_uam_login")].toString();
    lconf.isUamLogin = value == _("Y");
    value = dataMap[_("is_login_passCode")].toString();
    lconf.isLoginPasscode = value == _("Y");
    value = dataMap[_("is_sweep_login")].toString();
    lconf.isSweepLogin = value == _("Y");
    value = dataMap[_("is_login")].toString();
    lconf.isLogin = value == _("Y");
    value = dataMap[_("is_message_passCode")].toString();
    lconf.isMessagePasscode =  value.length() == 0 || value == _("Y") ? true : false;
    value = dataMap[_("queryUrl")].toString();
    if (!value.isEmpty()) {
        m_state.leftTicketUrl = _(BASEURL PUBLICNAME) + '/' + value;
    }

    if (!lconf.isLogin) {
        if (lconf.isUamLogin) {
            isUamLogin();
        } else {
            // 未登录：服务端不支持扫码登录这一事实，界面据此决定要不要给出扫码入口。
            // （原这里还有一层必然为假的 isLogin 判断，loginSucceeded 永远不会被触发，已删除）
            emit qrCodeLoginAvailable(false);
            m_keepLoginTimer.stop();
        }
    } else {
        loginSuccess();
    }
}

void LoginClient::onLogin()
{
    QUrl url = QStringLiteral(CHECK_LOGIN_PASSPORT_URL);
    ReqParam param;

    LoginConf &loginConf = LoginConf::instance();
    if (loginConf.isUamLogin) {
        param.put(_("username"), AppConfig::instance().snapshot()->getUserLoginInfo().userName);
        param.put(_("appid"), _(PASSPORT_APPID));
        http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { onLoginUamReply(reply_); });
    } else {
        loginForLocation();
    }
}

void LoginClient::onSmsVerificationLogin(const QString &verification_code)
{
    ReqParam param;
    QString encode_passwd;
    // 用户名和密码必须来自同一份配置快照，否则会拼出「新用户名 + 旧密码」的报文。
    const AppConfig::ConfigSnapshot cfg = AppConfig::instance().snapshot();
    param.put(_("sessionId"), QLatin1String(""));
    param.put(_("sig"), QLatin1String(""));
    param.put(_("if_check_slide_passcode_token"), QLatin1String(""));
    param.put(_("scene"), QLatin1String(""));
    param.put(_("checkMode"), "0");
    param.put(_("randCode"), verification_code);
    param.put(_("username"), core::Encoded(cfg->getUserLoginInfo().userName.toUtf8().toPercentEncoding()));
    encode_passwd = sm4_encrypt_ecb(cfg->getUserLoginInfo().passwd, SM4_KEY_SECRET);
    param.put(_("password"), core::Encoded('@' + encode_passwd.toUtf8().toPercentEncoding()));
    param.put(_("appid"), _(PASSPORT_APPID));

    LoginConf &loginConf = LoginConf::instance();
    if (loginConf.isUamLogin) {
        // 统一认证登录+短信验证
        loginForUam(param);
    } else {
        //本地登录+短信验证
        loginForLocationPasscode(param);
    }
}

void LoginClient::onLoginUamReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    ReqParam param;
    QString encode_passwd;
    const AppConfig::ConfigSnapshot cfg = AppConfig::instance().snapshot();
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
        return;
    int result_code = varMap[_("result_code")].toInt();
    if (result_code)
        return;
    int login_check_code = varMap[_("login_check_code")].toInt();
    switch (login_check_code) {
    case 0:
    case 1:
    case 2:
        param.put(_("sessionId"), QLatin1String(""));
        param.put(_("sig"), QLatin1String(""));
        param.put(_("if_check_slide_passcode_token"), QLatin1String(""));
        param.put(_("scene"), QLatin1String(""));
        param.put(_("randCode"), QLatin1String(""));
        param.put(_("username"), core::Encoded(cfg->getUserLoginInfo().userName.toUtf8().toPercentEncoding()));
        encode_passwd = sm4_encrypt_ecb(cfg->getUserLoginInfo().passwd, SM4_KEY_SECRET);
        param.put(_("password"), core::Encoded('@' + encode_passwd.toUtf8().toPercentEncoding()));
        param.put(_("appid"), _(PASSPORT_APPID));
        loginForUam(param);
        break;
    // 短信验证
    case 3:
        // 现在需要的是短信验证码这一事实：界面自己决定怎么呈现（弹窗还是切输入区）。
        emit loginStageChanged(core::LoginStage::SmsVerification);
        break;
    default:
        break;
    }
}

void LoginClient::isUamLogin()
{
    ReqParam data;
    QUrl url(QStringLiteral(PASSPORT_APPTK_STATIC));

    data.put(_("appid"), _(PASSPORT_APPID));
    http().send(HttpRequest::post(url, data), [this](QNetworkReply *reply_) { isUamLoginReply(reply_); });
}

void LoginClient::isUamLoginReply(QNetworkReply *reply)
{
    QVariantMap response;

    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);

    if (!replyCheck.isOk())
        return;

    int result_code = response[_("result_code")].toInt();
    if (result_code == 0) {
        passportUamtk();
    } else {
        emit loginStateLost();
        m_keepLoginTimer.stop();
        LoginConf &lconf = LoginConf::instance();
        // 服务端是否支持扫码登录：界面据此决定要不要给出扫码入口。
        emit qrCodeLoginAvailable(lconf.isSweepLogin);
    }
}

void LoginClient::loginForUam(ReqParam &param)
{
    ReqParam data;
    QUrl url = QStringLiteral(PASSPORT_LOGIN);
    QString encode_passwd;
    QList<std::pair<QString, QString>> headers;

    headers.push_back(std::pair("isPasswordCopy", QLatin1String("")));
    headers.push_back(std::pair("appFlag", QLatin1String("")));
    if (param.isEmpty()) {
        const AppConfig::ConfigSnapshot cfg = AppConfig::instance().snapshot();
        data.put(_("username"), core::Encoded(cfg->getUserLoginInfo().userName.toUtf8().toPercentEncoding()));
        encode_passwd = sm4_encrypt_ecb(cfg->getUserLoginInfo().passwd, SM4_KEY_SECRET);
        data.put(_("password"), core::Encoded('@' + encode_passwd.toUtf8().toPercentEncoding()));
        data.put(_("appid"), _(PASSPORT_APPID));
        data.put(_("answer"), QLatin1String(""));
        http().send(HttpRequest::post(url, data, headers), [this](QNetworkReply *reply_) { loginForUamReply(reply_); });
    } else {
        http().send(HttpRequest::post(url, param, headers), [this](QNetworkReply *reply_) { loginForUamReply(reply_); });
    }
}

void LoginClient::loginForUamReply(QNetworkReply *reply)
{
    QVariantMap response;

    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);

    if (!replyCheck.isOk())
        return;

    QString message = QStringLiteral("您的密码很久没有修改了，为降低安全风险，请您<a href=") + BASEURL + PUBLICNAME +
                      QStringLiteral("/forgetPassword/initforgetMyPassword") + QStringLiteral("重新设置密码后再登录");
    int result_code = response[_("result_code")].toInt();
    //qDebug() << "login result code: " << result_code;
    switch (result_code) {
    case 0:
        passportUamtk();
        break;
    case 91:
    case 92:
    case 94:
    case 95:
    case 97:
        break;
    case 101:
        emit loginMessage(message);
        break;
    default:
        message = response[_("result_message")].toString();
        emit loginMessage(message);
        break;
    }
    if (message.startsWith(_("用户名或密码错误"))) {
        // 回退到账号密码：这是"当前需要哪种凭据"这一事实的变化。
        emit loginStageChanged(core::LoginStage::UserNamePassword);
    }
}

void LoginClient::loginForLocationPasscode(ReqParam &param)
{
    QUrl url = QStringLiteral(LOGINAYSNSUGGEST);
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { loginForLocationPasscodeReply(reply_); });
}

void LoginClient::loginForLocation()
{
    ReqParam param;
    QString encode_passwd;
    const AppConfig::ConfigSnapshot cfg = AppConfig::instance().snapshot();
    param.put(_("loginUserDTO.user_name"), core::Encoded(cfg->getUserLoginInfo().userName.toUtf8().toPercentEncoding()));
    encode_passwd = sm4_encrypt_ecb(cfg->getUserLoginInfo().passwd, SM4_KEY_SECRET);
    param.put(_("userDTO.password"), core::Encoded('@' + encode_passwd.toUtf8().toPercentEncoding()));
    QUrl url = QStringLiteral(LOGINAYSNSUGGEST);
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { loginForLocationPasscodeReply(reply_); });
}

void LoginClient::loginForLocationPasscodeReply(QNetworkReply *reply)
{
    QVariantMap response;

    const core::ReplyResult replyCheck = http().replyIsOk(reply, response);

    if (!replyCheck.isOk())
        return;

    QVariantMap data = response[_("data")].toMap();
    QString loginCheck = response[_("loginCheck")].toString();
    QStringList messages = response[_("messages")].toStringList();
    if (loginCheck == "Y") {
        // 本地登录成功：与统一认证登录成功是同一个事实，只有 loginSucceeded 一个出口。
        // 走 loginSuccess() 才能把保活定时器与 initMy12306Api 一起带起来——
        // 以前这里只发一条"显示主窗口"的命令，保活与个人接口初始化都没启动。
        loginSuccess();
    } else if (!messages.isEmpty()) {
        emit loginMessage(messages[0]);
    } else {
        QString msg = data[_("message")].toString();
        if (!msg.isEmpty()) {
            emit loginMessage(msg);
        }
    }
}

void LoginClient::loginIndex()
{
    QUrl url(QStringLiteral(USERLOGIN));
    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { http().ignoreReply(reply_); });
}

void LoginClient::keepLogin()
{
    initMy12306Api();
}

void LoginClient::loginSuccess()
{
    emit loginSucceeded();
    initMy12306Api();
    if (!m_keepLoginTimer.isActive()) {
        m_keepLoginTimer.start();
    }
    // 登录成功后的「拉乘车人、取公网 IP、初始化余票」由组合根接线触发：
    // 登录域不该认识查票域和支付域（见 NetworkStack 里的 connect）。
}

void LoginClient::logout()
{
    QUrl url(_(LOGOUT));
    http().send(HttpRequest::get(url), [this](QNetworkReply *reply_) { logoutReply(reply_); });
}

void LoginClient::logoutReply(QNetworkReply *reply)
{
    const core::ReplyResult replyCheck = http().checkReplyOk(reply);
    if (!replyCheck.isOk())
        return;
    emit logoutSucceeded();
}

void LoginClient::createQrCode()
{
    ReqParam data;
    QUrl url = QStringLiteral(QR64);

    data.put(_("appid"), _(PASSPORT_APPID));
    http().send(HttpRequest::post(url, data), [this](QNetworkReply *reply_) { createQrCodeReply(reply_); });
    // 二维码正在获取中：界面据此转圈。
    emit qrCodeLoadingChanged(true);
}

void LoginClient::createQrCodeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        enum QNetworkReply::NetworkError errorNo = reply->error();

        if (errorNo != QNetworkReply::NoError) {
            // 断网/超时重试也没用，直接交给 UI 提示。
            if (errorNo == QNetworkReply::HostNotFoundError ||
                errorNo == QNetworkReply::TimeoutError) {
                emit qrCodeLoadingChanged(false);
                return;
            }
            // 其它错误（含 302 已由传输层重放、5xx）限次退避重试，
            // 立刻重发会形成请求风暴。
            if (m_qrCodeRetry >= kMaxQrCodeRetries) {
                logMessage(QStringLiteral("获取登录二维码失败，已重试 %1 次，"
                                                "请稍后再试")
                                     .arg(kMaxQrCodeRetries));
                emit qrCodeLoadingChanged(false);
                return;
            }
            ++m_qrCodeRetry;
            // 还要重试：加载状态保持不变（下一轮 createQrCode 会再发一次 true）。
            QTimer::singleShot(1000 * m_qrCodeRetry, this, [this]() { createQrCode(); });
        } else {
            emit qrCodeLoadingChanged(false);
        }
        return;
    }
    int result_code = varMap[_("result_code")].toInt();
    if (result_code != 0) {
        // Has error
        emit qrCodeLoadingChanged(false);
        return;
    }

    m_qrCodeRetry = 0;
    // 二维码已就绪：图片与轮询标识在 core 里解好包，界面直接用两个有类型的字段。
    emit qrCodeLoadingChanged(false);
    emit qrCodeReceived(core::QrCodePayload::parse(varMap));
}

void LoginClient::checkQrCode(const QString &uuid)
{
    QUrl url = QStringLiteral(CHECKQR);
    ReqParam param;
    param.put(_("RAIL_DEVICEID"), QLatin1String(""));
    param.put(("RAIL_EXPIRATION"), QLatin1String(""));
    param.put(_("uuid"), uuid);
    param.put(_("appid"), _(PASSPORT_APPID));
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { checkQrCodeReply(reply_); });
}

void LoginClient::checkQrCodeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
        return;

    int result_code = varMap[_("result_code")].toInt();
    emit qrCodeStatusChanged(result_code);
}

void LoginClient::sendSmsRequest(const QString &idCardNumTail)
{
    ReqParam param;
    param.put(_("appid"), _(PASSPORT_APPID));
    param.put(_("username"), AppConfig::instance().snapshot()->getUserLoginInfo().userName);
    param.put(_("castNum"), idCardNumTail);
    QUrl url = QStringLiteral(SMS_VERIFICATION);
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { sendSmsRequestReply(reply_); });
}

void LoginClient::sendSmsRequestReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
        return;
    QString message;
    int result_code = varMap[_("result_code")].toInt();
    switch (result_code) {
    case 0:
    case 6:
    case 11:
        message = varMap[_("result_message")].toString();
    default:
        break;
    }
    if (!message.isEmpty()) {
        emit loginReminderChanged(message);
    }
}

void LoginClient::passportUamtk()
{
    QUrl url(QStringLiteral(PASSPORT_UAMTK));
    ReqParam param;
    param.put(_("appid"), _(PASSPORT_APPID));

    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { passportUamtkReply(reply_); });
}

void LoginClient::passportUamtkReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
        return;
    //qDebug() << varMap;
    QString message = varMap[_("result_message")].toString();
    if (varMap[_("result_code")].toInt() == 0) {
        QString apptk = varMap[_("newapptk")].toString();
        if (!apptk.isEmpty())
            m_session.setApptk(apptk);
        passportUamtkClient(apptk);
    }  else if (!message.isEmpty()) {
        emit loginMessage(message);
    }
}

void LoginClient::passportUamtkClient(const QString &apptk)
{
    QUrl url(_(UAMAUTHCLIENT));
    ReqParam param;
    param.put(_("tk"), apptk);

    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { passportUamtkClientReply(reply_); });
}

void LoginClient::passportUamtkClientReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk())
        return;
    //qDebug() << varMap;
    QString message = varMap[_("result_message")].toString();
    if (varMap[_("result_code")].toInt() == 0) {
        const QString account = varMap[_("username")].toString();
        if (!account.isEmpty()) {
            // 账号属于界面要展示的信息，网络线程只上报，不写配置对象。
            logMessage(_("当前账号：%1").arg(account));
        }
        //loginSuccess();
        getLoginConf();
    }  else if (!message.isEmpty()) {
        emit loginMessage(message);
    }
}

void LoginClient::initMy12306Api()
{
    QUrl url = QStringLiteral(INITMY12306API);
    ReqParam param;
    http().send(HttpRequest::post(url, param), [this](QNetworkReply *reply_) { initMy12306ApiReply(reply_); });
}

void LoginClient::initMy12306ApiReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        QByteArray b = varMap[_("data")].toByteArray();
        if (!b.isEmpty()) {
            QString s = QString::fromUtf8(b);
            if (s.contains(_("/otn/login/init"))) {
                logMessage(_("当前登陆状态已失效，需要重新登陆"));
                // 登录态失效只是事实声明：要不要中止订单流、要不要停抓票，由组合根决定。
                emit loginStateLost();
                getLoginConf();
            }
        }
        return;
    }
    //qDebug() << varMap;
#if 0
    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        return;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        return;
    }
#endif
}
