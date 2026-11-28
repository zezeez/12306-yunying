#include "net/nethelper.h"
#include "core/domain/literals.h"
#include "net/orderflow/orderflowimpl.h"
#include "core/data/appdata.h"
#include "12306.h"
#include "core/data/loginconf.h"
#include "lib/sm4/include/sm4.h"

#include <QDebug>
#include <QUrl>

using namespace app;


void NetHelper::initLoginCookie()
{
    QUrl url = QStringLiteral(INITLOGINCOOKIE);

    get(url, &NetHelper::initLoginCookieReply);
}

void NetHelper::initLoginCookieReply(QNetworkReply *reply)
{
    if (checkReplyOk(reply) < 0)
        return;
}

void NetHelper::getLoginConf()
{
    ReqParam param;
    QUrl url = QStringLiteral(LOGINCONFURL);

    post(url, param, &NetHelper::getLoginConfReply);
}

void NetHelper::getLoginConfReply(QNetworkReply *reply)
{
    LoginConf &lconf = LoginConf::instance();
    QVariantMap response;

    if (replyIsOk(reply, response) < 0 )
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
        queryLeftTicketUrl = _(BASEURL PUBLICNAME) + '/' + value;
        qDebug() << "new left ticket query url: " << value;
    }

    if (!lconf.isLogin) {
        if (lconf.isUamLogin) {
            isUamLogin();
        } else {
            if (lconf.isLogin) {
                emit loginSucceeded();
            } else {
                // 隐藏扫码登录入口
                emit hideQrCodeTabRequested();
                // 本地登录
                /*if (lconf.isMessagePasscode) {
                    // 显示验证方式
                    emit showSmsVerificationRequested();
                }*/
                keepLoginTimer->stop();
    #ifdef HAS_CDN
                cdn.setMainCdn("");
    #endif
            }
        }
    } else {
        loginSuccess();
    }
}

void NetHelper::onLogin()
{
    QUrl url = QStringLiteral(CHECK_LOGIN_PASSPORT_URL);
    ReqParam param;
    SessionData *sessionData = &NetHelper::instance()->sessionData();

    LoginConf loginConf = LoginConf::instance();
    if (loginConf.isUamLogin) {
        param.put(_("username"), AppConfig::instance().data().getUserLoginInfo().userName);
        param.put(_("appid"), _(PASSPORT_APPID));
        post(url, param, &NetHelper::onLoginUamReply);
    } else {
        loginForLocation();
    }
}

void NetHelper::onSmsVerificationLogin(const QString &verification_code)
{
    ReqParam param;
    QString encode_passwd;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    param.put(_("sessionId"), _(""));
    param.put(_("sig"), _(""));
    param.put(_("if_check_slide_passcode_token"), _(""));
    param.put(_("scene"), _(""));
    param.put(_("checkMode"), "0");
    param.put(_("randCode"), verification_code);
    param.put(_("username"), AppConfig::instance().data().getUserLoginInfo().userName.toUtf8().toPercentEncoding());
    encode_passwd = sm4_encrypt_ecb(AppConfig::instance().data().getUserLoginInfo().passwd, SM4_KEY_SECRET);
    param.put(_("password"), '@' + encode_passwd.toUtf8().toPercentEncoding());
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

void NetHelper::onLoginUamReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    ReqParam param;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    QString encode_passwd;
    if (replyIsOk(reply, varMap) < 0)
        return;
    int result_code = varMap[_("result_code")].toInt();
    if (result_code)
        return;
    int login_check_code = varMap[_("login_check_code")].toInt();
    switch (login_check_code) {
    case 0:
    case 1:
    case 2:
        param.put(_("sessionId"), _(""));
        param.put(_("sig"), _(""));
        param.put(_("if_check_slide_passcode_token"), _(""));
        param.put(_("scene"), _(""));
        param.put(_("randCode"), _(""));
        param.put(_("username"), AppConfig::instance().data().getUserLoginInfo().userName.toUtf8().toPercentEncoding());
        encode_passwd = sm4_encrypt_ecb(AppConfig::instance().data().getUserLoginInfo().passwd, SM4_KEY_SECRET);
        param.put(_("password"), '@' + encode_passwd.toUtf8().toPercentEncoding());
        param.put(_("appid"), _(PASSPORT_APPID));
        loginForUam(param);
        break;
    // 短信验证
    case 3:
        emit hideUserNamePasswordRequested();
        emit showSmsVerificationRequested();
        break;
    default:
        break;
    }
}

void NetHelper::isUamLogin()
{
    ReqParam data;
    QUrl url(QStringLiteral(PASSPORT_APPTK_STATIC));

    data.put(_("appid"), _(PASSPORT_APPID));
    post(url, data, &NetHelper::isUamLoginReply);
}

void NetHelper::isUamLoginReply(QNetworkReply *reply)
{
    QVariantMap response;

    if (replyIsOk(reply, response) < 0)
        return;

    int result_code = response[_("result_code")].toInt();
    if (result_code == 0) {
        passportUamtk();
    } else {
        emit loginExpired();
        keepLoginTimer->stop();
        LoginConf &lconf = LoginConf::instance();
        if (lconf.isSweepLogin) {
            // 显示扫码登录入口
            //loginDialog->selectQrCodeTab();
            emit showQrCodeTabRequested();
        } else {
            // 隐藏扫码登录入口
            emit hideQrCodeTabRequested();
        }
#ifdef HAS_CDN
        cdn.setMainCdn("");
#endif
    }
}

void NetHelper::loginForUam(ReqParam &param)
{
    ReqParam data;
    QUrl url = QStringLiteral(PASSPORT_LOGIN);
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    QString encode_passwd;
    QList<std::pair<QString, QString>> headers;

    headers.push_back(std::pair("isPasswordCopy", _("")));
    headers.push_back(std::pair("appFlag", _("")));
    if (param.isEmpty()) {
        data.put(_("username"), AppConfig::instance().data().getUserLoginInfo().userName.toUtf8().toPercentEncoding());
        encode_passwd = sm4_encrypt_ecb(AppConfig::instance().data().getUserLoginInfo().passwd, SM4_KEY_SECRET);
        data.put(_("password"), '@' + encode_passwd.toUtf8().toPercentEncoding());
        data.put(_("appid"), _(PASSPORT_APPID));
        data.put(_("answer"), _(""));
        post(url, data, &NetHelper::loginForUamReply, headers);
    } else {
        post(url, param, &NetHelper::loginForUamReply, headers);
    }
}

void NetHelper::loginForUamReply(QNetworkReply *reply)
{
    QVariantMap response;

    if (replyIsOk(reply, response) < 0)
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
        emit messageBoxRequested(WarningMessage, _("Warning"), message);
        break;
    default:
        message = response[_("result_message")].toString();
        emit messageBoxRequested(WarningMessage, _("Warning"), message);
        break;
    }
    if (message.startsWith(_("用户名或密码错误"))) {
        emit hideSmsVerificationRequested();
        emit showUserNamePasswordRequested();
    }
}

void NetHelper::loginForLocationPasscode(ReqParam &param)
{
    QUrl url = QStringLiteral(LOGINAYSNSUGGEST);
    post(url, param, &NetHelper::loginForLocationPasscodeReply);
}

void NetHelper::loginForLocation()
{
    ReqParam param;
    QString encode_passwd;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    param.put(_("loginUserDTO.user_name"), AppConfig::instance().data().getUserLoginInfo().userName.toUtf8().toPercentEncoding());
    encode_passwd = sm4_encrypt_ecb(AppConfig::instance().data().getUserLoginInfo().passwd, SM4_KEY_SECRET);
    param.put(_("userDTO.password"), '@' + encode_passwd.toUtf8().toPercentEncoding());
    QUrl url = QStringLiteral(LOGINAYSNSUGGEST);
    post(url, param, &NetHelper::loginForLocationPasscodeReply);
}

void NetHelper::loginForLocationPasscodeReply(QNetworkReply *reply)
{
    QVariantMap response;

    if (replyIsOk(reply, response) < 0)
        return;

    QVariantMap data = response[_("data")].toMap();
    QString loginCheck = response[_("loginCheck")].toString();
    QStringList messages = response[_("messages")].toStringList();
    if (loginCheck == "Y") {
        emit mainWindowShowRequested();
    } else if (!messages.isEmpty()) {
        emit messageBoxRequested(WarningMessage, _("Warning"), messages[0]);
    } else {
        QString msg = data[_("message")].toString();
        if (!msg.isEmpty()) {
            emit messageBoxRequested(WarningMessage, _("Warning"), msg);
        }
    }
}

void NetHelper::loginIndex()
{
    QUrl url(QStringLiteral(USERLOGIN));
    get(url, &NetHelper::ignoreReply);
}

void NetHelper::keepLogin()
{
    initMy12306Api();
}

void NetHelper::loginSuccess()
{
    //emit statusMessageRequested(_("当前用户：%1").arg(AppConfig::instance().data().getUserLoginInfo().account));
    emit loginSucceeded();
    initMy12306Api();
    if (!keepLoginTimer->isActive()) {
        keepLoginTimer->start();
    }
    getPassengerInfo();
    getMyPublicIp();
    leftTicketInit();
}

void NetHelper::logout()
{
    QUrl url(_(LOGOUT));
    get(url, &NetHelper::logoutReply);
}

void NetHelper::logoutReply(QNetworkReply *reply)
{
    if (checkReplyOk(reply) < 0)
        return;
    emit logoutSucceeded();
#ifdef HAS_CDN
    cdn.setMainCdn("");
#endif
}

void NetHelper::createQrCode()
{
    ReqParam data;
    QUrl url = QStringLiteral(QR64);

    data.put(_("appid"), _(PASSPORT_APPID));
    post(url, data, &NetHelper::createQrCodeReply);
    emit showLoadingQrCodeRequested();
}

void NetHelper::createQrCodeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        enum QNetworkReply::NetworkError errorNo = reply->error();

        if (errorNo != QNetworkReply::NoError) {
            if (errorNo != QNetworkReply::HostNotFoundError &&
                errorNo != QNetworkReply::TimeoutError) {
                createQrCode();
            }
            return;
        }
        return;
    }
    int result_code = varMap[_("result_code")].toInt();
    if (result_code != 0) {
        // Has error
        return;
    }

    emit loadedQrCodeReceived(varMap);
}

void NetHelper::checkQrCode(const QString &uuid)
{
    QUrl url = QStringLiteral(CHECKQR);
    ReqParam param;
    param.put(_("RAIL_DEVICEID"), _(""));
    param.put(("RAIL_EXPIRATION"), _(""));
    param.put(_("uuid"), uuid);
    param.put(_("appid"), _(PASSPORT_APPID));
    post(url, param, &NetHelper::checkQrCodeReply);
}

void NetHelper::checkQrCodeReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0)
        return;

    int result_code = varMap[_("result_code")].toInt();
    emit qrCodeStatusChanged(result_code);
}

void NetHelper::sendSmsRequest(const QString &idCardNumTail)
{
    ReqParam param;
    SessionData *sessionData = &NetHelper::instance()->sessionData();
    param.put(_("appid"), _(PASSPORT_APPID));
    param.put(_("username"), AppConfig::instance().data().getUserLoginInfo().userName);
    param.put(_("castNum"), idCardNumTail);
    QUrl url = QStringLiteral(SMS_VERIFICATION);
    post(url, param, &NetHelper::sendSmsRequestReply);
}

void NetHelper::sendSmsRequestReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0)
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

void NetHelper::passportUamtk()
{
    QUrl url(QStringLiteral(PASSPORT_UAMTK));
    ReqParam param;
    param.put(_("appid"), _(PASSPORT_APPID));

    post(url, param, &NetHelper::passportUamtkReply);
}

void NetHelper::passportUamtkReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;
    QString message = varMap[_("result_message")].toString();
    if (varMap[_("result_code")].toInt() == 0) {
        QString apptk = varMap[_("newapptk")].toString();
        if (!apptk.isEmpty())
            NetHelper::instance()->sessionData().setApptk(apptk);
        passportUamtkClient(apptk);
    }  else if (!message.isEmpty()) {
        emit messageBoxRequested(WarningMessage, _("Warning"), message);
    }
}

void NetHelper::passportUamtkClient(const QString &apptk)
{
    QUrl url(_(UAMAUTHCLIENT));
    ReqParam param;
    param.put(_("tk"), apptk);

    post(url, param, &NetHelper::passportUamtkClientReply);
}

void NetHelper::passportUamtkClientReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0)
        return;
    //qDebug() << varMap;
    QString message = varMap[_("result_message")].toString();
    if (varMap[_("result_code")].toInt() == 0) {
        QString account = varMap[_("username")].toString();
        if (!account.isEmpty())
            AppConfig::instance().data().getUserLoginInfo().account = account;
        //loginSuccess();
        getLoginConf();
    }  else if (!message.isEmpty()) {
        emit messageBoxRequested(WarningMessage, _("Warning"), message);
    }
}

void NetHelper::initMy12306Api()
{
    QUrl url = QStringLiteral(INITMY12306API);
    ReqParam param;
    post(url, param, &NetHelper::initMy12306ApiReply);
    qDebug() << __FUNCTION__;
}

void NetHelper::initMy12306ApiReply(QNetworkReply *reply)
{
    QVariantMap varMap;
    if (replyIsOk(reply, varMap) < 0) {
        QByteArray b = varMap[_("data")].toByteArray();
        if (!b.isEmpty()) {
            QString s = QString::fromUtf8(b);
            if (s.contains(_("/otn/login/init"))) {
                emit logMessage(_("当前登陆状态已失效，需要重新登陆"));
                // 有流程在跑就先中止再回登录流程；orderFlow 是否在跑看状态机，不再看 runStatus。
                if (orderFlowImpl && orderFlowImpl->isBusy()) {
                    if (orderFlowImpl->orderState() != app::OrderFlowIdle) {
                        orderFlowImpl->handleError();
                    }
                    emit grabToggleRequested();
                }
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
