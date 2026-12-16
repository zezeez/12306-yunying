#include <QtTest>

#include "core/protocol/qrcode.h"
#include "core/protocol/saletime.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/updateinfo.h"
#include "core/protocol/wxnotify.h"
#include "core/protocol/http_reply.h"
#include "core/login/login_flow.h"

// 协议回包 → core 值类型，以及传输层响应分类。
//
// 这些键名以前散在界面与流程里（"image"/"uuid"、"data"→"data"、
// "station_telecode"…），解析搬进 core 之后，键名就成了 core 的责任：
// 写错一个键，界面只会安静地拿到空值。这类错误只有测试能发现。
//
// 响应分类也归这一套：判定函数 core::classifyReply 的本体就在 core，
// 它的行为锁在这里（net 套件另有一份历史用例）。重定向必须封顶，
// 否则被 302 循环拖死（也曾经把 302 的 body 当业务 JSON 解析）。
class ProtocolPayloadTest : public QObject
{
    Q_OBJECT

private slots:
    void parsesQrCodePayload();
    void parsesStopStationTable();
    void parsesStopStationTableWithoutExtras();
    void parsesSaleTimeStations();
    void parsesSaleTimeCatalog();
    void parsesRelayTimeList();
    void parsesWxNotifyReply();
    void parsesWxNotifyStatus();
    void parsesWxNotifyStatusWithBrokenJson();
    void parsesUpdateInfo();

    void capsRedirectAtMaxFollows();
    void keepsRedirectingBelowCap();
    void treatsRedirectWithoutTargetAsLimit();
    void treatsUnlimitedRedirectsAsNeverCapped();
    void rejectsNonHttpsOrForeignRedirectTargets();
    void separatesStatusErrorFromTransportError();
    void usesQtAlignedTransportErrorCodes();
    void treatsNonJsonBodyAsNotJson();

    void parsesLocalLoginReplyFromBrowserCapture();
    void localLoginParamsUseSm4Wrapper();
    void uamLoginParamsEncryptPasswordAndCarryJsFields();
    void smsLoginParamsEncryptPassword();
    void webLoginParamsCarryJsonAtt();
    void validatesCredentialsLike12306Page();
};

void ProtocolPayloadTest::capsRedirectAtMaxFollows()
{
    // 已跟随次数达到上限：这次的 3xx 不再重放，直接判定为超限。
    core::ReplyFacts facts;
    facts.httpStatus = 302;
    facts.hasRedirectTarget = true;
    facts.redirectCount = 5;
    facts.maxRedirects = 5;
    QCOMPARE(core::classifyReply(facts), core::ReplyKind::RedirectLimit);
}

void ProtocolPayloadTest::keepsRedirectingBelowCap()
{
    // 还没到上限：本次响应只是"不算数"，由重放方接着跟。
    core::ReplyFacts facts;
    facts.httpStatus = 302;
    facts.hasRedirectTarget = true;
    facts.redirectCount = 4;
    facts.maxRedirects = 5;
    QCOMPARE(core::classifyReply(facts), core::ReplyKind::Redirect);
}

void ProtocolPayloadTest::treatsRedirectWithoutTargetAsLimit()
{
    // 服务端让跳转却没给 Location：跟下去没有意义，同样按超限处理。
    core::ReplyFacts facts;
    facts.httpStatus = 302;
    facts.hasRedirectTarget = false;
    facts.redirectCount = 0;
    facts.maxRedirects = 5;
    QCOMPARE(core::classifyReply(facts), core::ReplyKind::RedirectLimit);
}

void ProtocolPayloadTest::treatsUnlimitedRedirectsAsNeverCapped()
{
    // 上限 0 表示不限：即使已经跟了很多次也不判定为超限。
    core::ReplyFacts facts;
    facts.httpStatus = 302;
    facts.hasRedirectTarget = true;
    facts.redirectCount = 99;
    facts.maxRedirects = 0;
    QCOMPARE(core::classifyReply(facts), core::ReplyKind::Redirect);
}

void ProtocolPayloadTest::rejectsNonHttpsOrForeignRedirectTargets()
{
    // 重定向只跟 https + 12306 白名单主机，避免 POST body/自定义头外泄。
    QVERIFY(core::isAllowedRedirectTarget(
        QUrl(QStringLiteral("https://kyfw.12306.cn/otn/login/checkUser"))));
    QVERIFY(core::isAllowedRedirectTarget(
        QUrl(QStringLiteral("https://epay.12306.cn/pay/payGateway"))));
    QVERIFY(!core::isAllowedRedirectTarget(
        QUrl(QStringLiteral("http://kyfw.12306.cn/otn/login/checkUser"))));
    QVERIFY(!core::isAllowedRedirectTarget(
        QUrl(QStringLiteral("https://evil.kyfw.12306.cn/steal"))));
    QVERIFY(!core::isAllowedRedirectTarget(
        QUrl(QStringLiteral("https://evil.example/steal"))));
    QVERIFY(!core::isAllowedRedirectTarget(QUrl()));
}

void ProtocolPayloadTest::usesQtAlignedTransportErrorCodes()
{
    // 错误码与 QNetworkReply::NetworkError 数值对齐；net 套件另有映射断言。
    // ConnectionRefusedError=1 是明确失败，旧实现误判为可重试。
    using Code = core::NetworkErrorCode;
    QVERIFY(!core::isRetryableTransportError(core::networkErrorCode(Code::ConnectionRefused)));
    QVERIFY(core::isRetryableTransportError(core::networkErrorCode(Code::RemoteHostClosed)));
    QVERIFY(core::isRetryableTransportError(core::networkErrorCode(Code::HostNotFound)));
    QVERIFY(core::isRetryableTransportError(core::networkErrorCode(Code::Timeout)));
    QVERIFY(core::isRetryableTransportError(core::networkErrorCode(Code::TemporaryNetworkFailure)));
    QVERIFY(core::isRetryableTransportError(core::networkErrorCode(Code::NetworkSessionFailed)));
    QVERIFY(core::isRetryableTransportError(core::networkErrorCode(Code::Unknown)));
    QVERIFY(!core::isRetryableTransportError(core::networkErrorCode(Code::SslHandshakeFailed)));
}

void ProtocolPayloadTest::separatesStatusErrorFromTransportError()
{
    // 4xx 自带 HTTP 状态码：是"服务器明确拒绝"，不是"网络异常"。
    core::ReplyFacts facts;
    facts.httpStatus = 404;
    facts.networkError = 404;
    QCOMPARE(core::classifyReply(facts), core::ReplyKind::HttpStatusError);

    // 真正断连：没有状态码，属于传输错误。
    core::ReplyFacts broken;
    broken.networkError = 99;
    QCOMPARE(core::classifyReply(broken), core::ReplyKind::TransportError);
}

void ProtocolPayloadTest::treatsNonJsonBodyAsNotJson()
{
    // 内容类型判定与"响应是否到达"分开：HTML 错误页是 NotJson。
    QCOMPARE(core::classifyContentType(QByteArray("text/html")), core::ReplyKind::NotJson);
    QCOMPARE(core::classifyContentType(QByteArray("application/json; charset=utf-8")),
             core::ReplyKind::Ok);
}

void ProtocolPayloadTest::parsesQrCodePayload()
{
    // "hello" 的 base64
    const QVariantMap payload{
        {QStringLiteral("image"), QByteArray("aGVsbG8=")},
        {QStringLiteral("uuid"), QStringLiteral("uuid-1")}
    };
    const core::QrCodePayload parsed = core::QrCodePayload::parse(payload);
    QCOMPARE(parsed.uuid, QStringLiteral("uuid-1"));
    QCOMPARE(parsed.image, QByteArray("hello"));
    QVERIFY(!parsed.isEmpty());
}

void ProtocolPayloadTest::parsesStopStationTable()
{
    const QVariantMap firstRow{
        {QStringLiteral("station_no"), QStringLiteral("1")},
        {QStringLiteral("station_name"), QStringLiteral("北京南")},
        {QStringLiteral("arrive_time"), QStringLiteral("10:00")},
        {QStringLiteral("start_time"), QStringLiteral("10:05")},
        {QStringLiteral("stopover_time"), QStringLiteral("5")},
        {QStringLiteral("station_train_code"), QStringLiteral("G1")},
        {QStringLiteral("start_station_name"), QStringLiteral("北京南")},
        {QStringLiteral("end_station_name"), QStringLiteral("上海虹桥")},
        {QStringLiteral("train_class_name"), QStringLiteral("高速动车")},
        {QStringLiteral("service_type"), QStringLiteral("1")}
    };
    const QVariantMap secondRow{
        {QStringLiteral("station_no"), QStringLiteral("2")},
        {QStringLiteral("station_name"), QStringLiteral("上海虹桥")},
        {QStringLiteral("arrive_time"), QStringLiteral("14:00")},
        {QStringLiteral("start_time"), QStringLiteral("14:05")},
        {QStringLiteral("stopover_time"), QStringLiteral("5")}
    };
    const QVariantMap payload{
        {QStringLiteral("data"),
         QVariantMap{{QStringLiteral("data"), QVariantList{firstRow, secondRow}}}}
    };

    const core::StopStationTable table = core::StopStationTable::parse(payload);
    QCOMPARE(table.rows.size(), 2);
    QCOMPARE(table.trainCode, QStringLiteral("G1"));
    QCOMPARE(table.startStationName, QStringLiteral("北京南"));
    QCOMPARE(table.endStationName, QStringLiteral("上海虹桥"));
    QCOMPARE(table.trainClassName, QStringLiteral("高速动车"));
    QVERIFY(table.airConditioned);
    QCOMPARE(table.rows.at(0).stationNo, QStringLiteral("1"));
    QCOMPARE(table.rows.at(0).stationName, QStringLiteral("北京南"));
    QCOMPARE(table.rows.at(0).arriveTime, QStringLiteral("10:00"));
    QCOMPARE(table.rows.at(0).startTime, QStringLiteral("10:05"));
    QCOMPARE(table.rows.at(0).stopoverTime, QStringLiteral("5"));
    QCOMPARE(table.rows.at(1).stationName, QStringLiteral("上海虹桥"));
}

void ProtocolPayloadTest::parsesStopStationTableWithoutExtras()
{
    // 首行没有车次信息时：表格仍要能解出来，摘要字段留空。
    const QVariantMap payload{
        {QStringLiteral("data"),
         QVariantMap{{QStringLiteral("data"),
                      QVariantList{QVariantMap{{QStringLiteral("station_name"),
                                               QStringLiteral("北京南")}}}}}}
    };
    const core::StopStationTable table = core::StopStationTable::parse(payload);
    QCOMPARE(table.rows.size(), 1);
    QVERIFY(table.trainCode.isEmpty());
    QVERIFY(table.airConditioned);
}

void ProtocolPayloadTest::parsesSaleTimeStations()
{
    const QVariantMap payload{
        {QStringLiteral("data"),
         QStringList{QStringLiteral("VNP,北京南"), QStringLiteral("SHH,上海虹桥"),
                     QStringLiteral("bad-item")}}
    };
    const core::SaleTimeStations stations = core::SaleTimeStations::parse(payload);
    QCOMPARE(stations.codeToName.size(), 2);
    QCOMPARE(stations.codeToName.value(QStringLiteral("VNP")), QStringLiteral("北京南"));
    QCOMPARE(stations.codeToName.value(QStringLiteral("SHH")), QStringLiteral("上海虹桥"));
}

void ProtocolPayloadTest::parsesSaleTimeCatalog()
{
    const QVariantMap payload{
        {QStringLiteral("status"), true},
        {QStringLiteral("data"),
         QVariantList{QVariantMap{{QStringLiteral("station_telecode"), QStringLiteral("VNP")},
                                  {QStringLiteral("sale_time"), QStringLiteral("1230")}},
                      QVariantMap{{QStringLiteral("station_telecode"), QStringLiteral("SHH")},
                                  {QStringLiteral("sale_time"), QStringLiteral("1400")}}}}
    };
    const core::SaleTimeCatalog catalog = core::SaleTimeCatalog::parse(payload);
    QVERIFY(catalog.ok);
    QCOMPARE(catalog.saleTimeByStationCode.value(QStringLiteral("VNP")), QStringLiteral("1230"));
    QCOMPARE(catalog.saleTimeByStationCode.value(QStringLiteral("SHH")), QStringLiteral("1400"));
}

void ProtocolPayloadTest::parsesRelayTimeList()
{
    const QVariantMap payload{
        {QStringLiteral("data"),
         QVariantList{QVariantMap{{QStringLiteral("from_station_telecode"), QStringLiteral("VNP")},
                                  {QStringLiteral("to_station_telecode"), QStringLiteral("SHH")},
                                  {QStringLiteral("relay_time"), 90}}}}
    };
    const core::RelayTimeList relays = core::RelayTimeList::parse(payload);
    QCOMPARE(relays.entries.size(), 1);
    QCOMPARE(relays.entries.at(0).fromStationCode, QStringLiteral("VNP"));
    QCOMPARE(relays.entries.at(0).toStationCode, QStringLiteral("SHH"));
    QCOMPARE(relays.entries.at(0).relayMinutes, 90);
}

void ProtocolPayloadTest::parsesWxNotifyReply()
{
    const QVariantMap payload{
        {QStringLiteral("data"),
         QVariantMap{{QStringLiteral("errno"), 0},
                     {QStringLiteral("error"), QString()},
                     {QStringLiteral("pushid"), QStringLiteral("push-1")},
                     {QStringLiteral("readkey"), QStringLiteral("read-1")}}}
    };
    const core::WxNotifyReply reply = core::WxNotifyReply::parse(payload);
    QCOMPARE(reply.errorCode, 0);
    QVERIFY(reply.errorText.isEmpty());
    QCOMPARE(reply.pushId, QStringLiteral("push-1"));
    QCOMPARE(reply.readKey, QStringLiteral("read-1"));
}

void ProtocolPayloadTest::parsesWxNotifyStatus()
{
    const QVariantMap payload{
        {QStringLiteral("data"),
         QVariantMap{{QStringLiteral("errno"), 0},
                     {QStringLiteral("error"), QString()},
                     {QStringLiteral("wxstatus"),
                      QByteArray(R"({"errcode":0,"errmsg":"ok"})")}}}
    };
    const core::WxNotifyStatus status = core::WxNotifyStatus::parse(payload);
    QCOMPARE(status.errorCode, 0);
    QVERIFY(status.hasStatus);
    QVERIFY(status.statusParsed);
    QCOMPARE(status.statusCode, 0);
    QCOMPARE(status.statusText, QStringLiteral("ok"));
}

void ProtocolPayloadTest::parsesWxNotifyStatusWithBrokenJson()
{
    // wxstatus 不是合法 JSON：状态"不可读"，但不能当成失败。
    const QVariantMap payload{
        {QStringLiteral("data"),
         QVariantMap{{QStringLiteral("errno"), 0},
                     {QStringLiteral("wxstatus"), QByteArray("not-json")}}}
    };
    const core::WxNotifyStatus status = core::WxNotifyStatus::parse(payload);
    QCOMPARE(status.errorCode, 0);
    QVERIFY(status.hasStatus);
    QVERIFY(!status.statusParsed);

    // 没有 wxstatus 字段：状态未知。
    const core::WxNotifyStatus empty =
        core::WxNotifyStatus::parse(QVariantMap{{QStringLiteral("data"), QVariantMap{}}});
    QVERIFY(!empty.hasStatus);
}

void ProtocolPayloadTest::parsesUpdateInfo()
{
    const QVariantMap payload{
        {QStringLiteral("status"), 1},
        {QStringLiteral("verInfo"),
         QVariantMap{{QStringLiteral("version"), QStringLiteral("6.12.2")},
                     {QStringLiteral("downloadUrl"), QStringLiteral("https://example.com/update.7z")},
                     {QStringLiteral("sha256"), QStringLiteral("abc123")},
                     {QStringLiteral("changeLog"), QStringLiteral("fixes")}}}
    };
    const core::UpdateInfo info = core::UpdateInfo::parse(payload, QStringLiteral("Windows"));
    // 没有签名的清单：字段仍在，但不能进入安装流程。
    QVERIFY(!info.signatureValid);
    QVERIFY(info.hasUpdate());
    QVERIFY(!info.hasError());
    QVERIFY(info.versionValid);
    QCOMPARE(info.version, QStringLiteral("6.12.2"));
    QCOMPARE(info.downloadUrl, QStringLiteral("https://example.com/update.7z"));
    QCOMPARE(info.sha256, QStringLiteral("abc123"));
    QCOMPARE(info.changeLog, QStringLiteral("fixes"));

    const core::UpdateInfo failed =
        core::UpdateInfo::parse(QVariantMap{{QStringLiteral("status"), 2},
                                             {QStringLiteral("msg"), QStringLiteral("boom")}},
                                QStringLiteral("Windows"));
    QVERIFY(failed.hasError());
    QCOMPARE(failed.errorText, QStringLiteral("boom"));

    const core::UpdateInfo upToDate =
        core::UpdateInfo::parse(QVariantMap{{QStringLiteral("status"), 0}},
                                QStringLiteral("Windows"));
    QVERIFY(!upToDate.hasUpdate());
    QVERIFY(!upToDate.hasError());

    // 版本号在解析处就判死，后面 nobody 会拿它去拼目录。
    const core::UpdateInfo traversal =
        core::UpdateInfo::parse(QVariantMap{
            {QStringLiteral("status"), 1},
            {QStringLiteral("verInfo"),
             QVariantMap{{QStringLiteral("version"), QStringLiteral("x/../../evil")}}}},
            QStringLiteral("Windows"));
    QVERIFY(traversal.hasUpdate());
    QVERIFY(!traversal.versionValid);

    // 端到端签名：内置公钥对应私钥签出的真实清单通过；摘要、平台任一字段
    // 被改动，或换一个平台解释，签名都失效。
    const QString signedDigest = QStringLiteral(
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const QVariantMap signedPayload{
        {QStringLiteral("status"), 1},
        {QStringLiteral("verInfo"),
         QVariantMap{
             {QStringLiteral("version"), QStringLiteral("0.5.0")},
             {QStringLiteral("downloadUrl"), QStringLiteral("https://update.your_domain.com/yuny.zip")},
             {QStringLiteral("sha256"), signedDigest},
             {QStringLiteral("signature"),
              QStringLiteral("WI/Ku+Ic5MfCyuiWkM+LMK+SXP8wf37WtcLuXap+o28KwEkwTZv+vsi+kXUD5rqLIsqNzta9w3+U6Z1Jbk/qAA==")},
         }}
    };
    const core::UpdateInfo signedInfo =
        core::UpdateInfo::parse(signedPayload, QStringLiteral("Windows"));
    QVERIFY(signedInfo.hasUpdate());
    QVERIFY(signedInfo.signatureValid);

    // 摘要被换成攻击者自己包的哈希：签名立刻失效。
    QVariantMap tampered = signedPayload;
    QVariantMap verInfo = tampered.value(QStringLiteral("verInfo")).toMap();
    verInfo.insert(QStringLiteral("sha256"),
                   QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000"));
    tampered.insert(QStringLiteral("verInfo"), verInfo);
    QVERIFY(!core::UpdateInfo::parse(tampered, QStringLiteral("Windows")).signatureValid);

    // 平台字段也在签名覆盖范围内：同一份清单不能换个平台就装。
    QVERIFY(!core::UpdateInfo::parse(signedPayload, QStringLiteral("Linux")).signatureValid);

    // 版本字段被改（诱导装旧包或路径逃逸）：签名同样失效。
    verInfo = signedPayload.value(QStringLiteral("verInfo")).toMap();
    verInfo.insert(QStringLiteral("version"), QStringLiteral("0.4.0"));
    tampered.insert(QStringLiteral("verInfo"), verInfo);
    QVERIFY(!core::UpdateInfo::parse(tampered, QStringLiteral("Windows")).signatureValid);
}

// 浏览器用测试账号走一遍后抓到的回包/表单：这些分支以前只靠真站验证，
// 现在把解析和参数构造钉在 core，net 层只负责发请求与推进状态。
void ProtocolPayloadTest::parsesLocalLoginReplyFromBrowserCapture()
{
    QVariantMap data;
    data.insert(QStringLiteral("uamflag"), QStringLiteral("1"));
    data.insert(QStringLiteral("message"), QStringLiteral("非法请求"));
    QVariantMap reply;
    reply.insert(QStringLiteral("status"), true);
    reply.insert(QStringLiteral("data"), data);

    const core::loginflow::LocalLoginReply result =
        core::loginflow::parseLocalLoginReply(reply);
    QVERIFY(result.accepted);
    QVERIFY(!result.loginOk);
    QVERIFY(result.uamRequired);
    QVERIFY(!result.refreshCaptcha);
    QCOMPARE(result.notice, QStringLiteral("非法请求"));

    QVariantMap okData;
    okData.insert(QStringLiteral("loginCheck"), QStringLiteral("Y"));
    okData.insert(QStringLiteral("otherMsg"), QStringLiteral("请先完善资料"));
    QVariantMap okReply;
    okReply.insert(QStringLiteral("status"), true);
    okReply.insert(QStringLiteral("data"), okData);
    const core::loginflow::LocalLoginReply ok = core::loginflow::parseLocalLoginReply(okReply);
    QVERIFY(ok.loginOk);
    QCOMPARE(ok.otherMessage, QStringLiteral("请先完善资料"));

    QVariantMap rejected;
    rejected.insert(QStringLiteral("status"), false);
    QVERIFY(!core::loginflow::parseLocalLoginReply(rejected).accepted);
}

void ProtocolPayloadTest::localLoginParamsUseSm4Wrapper()
{
    core::RequestParams params;
    core::loginflow::fillLocalLoginParams(params, QStringLiteral("testuser123"),
                                          QStringLiteral("123456789"));
    const QString body = params.toString();
    QVERIFY(body.startsWith(QStringLiteral("loginUserDTO.user_name=testuser123&"
                                            "userDTO.password=%40")));
    QVERIFY(!body.contains(QStringLiteral("password=123456789")));
}

void ProtocolPayloadTest::uamLoginParamsEncryptPasswordAndCarryJsFields()
{
    // N26：/passport/web/login 的密码必须 '@'+SM4-ECB(明文) 再整体编码（'@'→%40），
    // 且补齐 JS 0 分支字段；绝不能是明文原文。
    core::RequestParams params;
    core::loginflow::fillUamLoginParams(params, QStringLiteral("testuser123"),
                                        QStringLiteral("123456789"));
    const QString body = params.toString();
    QVERIFY(body.contains(QStringLiteral("username=testuser123")));
    QVERIFY(body.contains(QStringLiteral("appid=otn")));
    QVERIFY(body.contains(QStringLiteral("password=%40")));
    QVERIFY(!body.contains(QStringLiteral("password=123456789")));
    QVERIFY(body.contains(QStringLiteral("if_check_slide_passcode_token=")));
    QVERIFY(body.contains(QStringLiteral("scene=")));
    QVERIFY(body.contains(QStringLiteral("checkMode=")));
    QVERIFY(body.contains(QStringLiteral("randCode=")));
}

void ProtocolPayloadTest::smsLoginParamsEncryptPassword()
{
    // N26：UAM 与本地两条短信链路对密码编码一致，均为 '@'+SM4-ECB，不再是明文。
    core::RequestParams uam;
    core::loginflow::fillSmsLoginParams(uam, QStringLiteral("testuser123"),
                                        QStringLiteral("123456789"),
                                        QStringLiteral("654321"));
    QVERIFY(uam.toString().contains(QStringLiteral("randCode=654321")));
    QVERIFY(uam.toString().contains(QStringLiteral("password=%40")));
    QVERIFY(!uam.toString().contains(QStringLiteral("password=123456789")));
}

void ProtocolPayloadTest::webLoginParamsCarryJsonAtt()
{
    core::RequestParams params;
    core::loginflow::fillWebLoginParams(params);
    QCOMPARE(params.toString(), QStringLiteral("_json_att="));
}

void ProtocolPayloadTest::validatesCredentialsLike12306Page()
{
    QVERIFY(core::loginflow::isValidUserName(QStringLiteral("testuser123")));
    QVERIFY(core::loginflow::isValidUserName(QStringLiteral("13800138000")));
    QVERIFY(core::loginflow::isValidUserName(QStringLiteral("a.b@example.com")));
    QVERIFY(!core::loginflow::isValidUserName(QString()));
    QVERIFY(!core::loginflow::isValidUserName(QStringLiteral("用户甲")));

    QVERIFY(!core::loginflow::isValidPassword(QStringLiteral("12345")));
    QVERIFY(core::loginflow::isValidPassword(QStringLiteral("123456")));
}

QTEST_APPLESS_MAIN(ProtocolPayloadTest)

#include "tst_protocol.moc"