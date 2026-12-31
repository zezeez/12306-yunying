#include <QtTest/QtTest>

#include <QDate>
#include <QLocale>
#include <QUrl>

#include "core/protocol/request_params.h"

// RequestParams 是组装 12306 表单体的唯一入口。这里固定四件事：
//   1. 拼接顺序与分隔符；
//   2. 序列化一次成型（没有尾随 '&'，也不需要调用方记得 finish()）；
//   3. 普通值在 put() 时完成百分号编码（站名里的 '&' '=' ' ' 不会破坏表单体）；
//   4. Encoded 值原样输出（已编码的、或含协议分隔符的结构串不能二次编码）。
class RequestParamsTest : public QObject
{
    Q_OBJECT

private slots:
    void emptyByDefault();
    void appendsPairsWithSeparator();
    void serializationTrimsTrailingSeparator();
    void serializationIsStableOnEmpty();
    void keepsEmptyValues();
    void keysOnlyExposesNames();
    void keysSurviveSerialization();
    void encodedValueIsNotReEncoded();
    void rawValueIsPercentEncoded();
    void rawValueEscapesReservedCharacters();
    void encodedValueKeepsProtocolSeparators();
    void preEncodedTokenIsDecodedBeforePut();
    void plainTokenSurvivesDecodeBeforePut();
    void trainDateIsEncodedExactlyOnce();
    void repeatedSerializationDoesNotMutate();
};

void RequestParamsTest::emptyByDefault()
{
    core::RequestParams params;
    QVERIFY(params.isEmpty());
    QVERIFY(params.toString().isEmpty());
    QCOMPARE(params.count(), 0);
}

void RequestParamsTest::appendsPairsWithSeparator()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    QCOMPARE(params.toString(), QStringLiteral("a=1&b=2"));
    QVERIFY(!params.isEmpty());
    QCOMPARE(params.count(), 2);
}

void RequestParamsTest::serializationTrimsTrailingSeparator()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    // 旧接口要先 finish() 再 get()；现在序列化本身就不带尾随 '&'，
    // 也不会因为忘了 finish() 把未收尾的缓冲区发出去。
    QCOMPARE(params.toString(), QStringLiteral("a=1&b=2"));
    QCOMPARE(params.toUtf8(), QByteArray("a=1&b=2"));
}

void RequestParamsTest::serializationIsStableOnEmpty()
{
    core::RequestParams params;
    QVERIFY(params.toString().isEmpty());
    QVERIFY(params.toUtf8().isEmpty());
}

void RequestParamsTest::keepsEmptyValues()
{
    core::RequestParams params;
    params.put(QStringLiteral("empty"), QString());
    QCOMPARE(params.toString(), QStringLiteral("empty="));
}

void RequestParamsTest::keysOnlyExposesNames()
{
    core::RequestParams params;
    params.put(QStringLiteral("passengerInfo"),
               core::Encoded(QStringLiteral("1%23%E5%BC%A0%E4%B8%89%231%23110101199001011234")));
    params.put(QStringLiteral("_json_att"), QString());
    QCOMPARE(params.keys(), (QStringList{QStringLiteral("passengerInfo"), QStringLiteral("_json_att")}));
}

void RequestParamsTest::keysSurviveSerialization()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    QCOMPARE(params.toString(), QStringLiteral("a=1&b=2"));
    QCOMPARE(params.keys(), (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
}

// 已编码的值必须原样进入表单体：再编码一次会把 %23 变成 %2523，
// 服务器解出来就是字面量 %23，登录与支付都会挂。
void RequestParamsTest::encodedValueIsNotReEncoded()
{
    core::RequestParams params;
    params.put(QStringLiteral("username"),
               core::Encoded(QStringLiteral("%E5%BC%A0%E4%B8%89%23%2B")));
    QCOMPARE(params.toString(), QStringLiteral("username=%E5%BC%A0%E4%B8%89%23%2B"));
}

// 普通值（站名、用户名、日期）由构建器编码。失效场景：这些值原样塞进表单体，
// 含 '&' '=' ' ' 时会把后面的参数整个吞掉。
void RequestParamsTest::rawValueIsPercentEncoded()
{
    core::RequestParams params;
    params.put(QStringLiteral("query_from_station_name"), QStringLiteral("北京南"));
    QCOMPARE(params.toString(),
             QStringLiteral("query_from_station_name=%E5%8C%97%E4%BA%AC%E5%8D%97"));
}

void RequestParamsTest::rawValueEscapesReservedCharacters()
{
    core::RequestParams params;
    params.put(QStringLiteral("q"), QStringLiteral("a&b=c d+e"));
    QCOMPARE(params.toString(), QStringLiteral("q=a%26b%3Dc%20d%2Be"));
}

// 结构串（passengerTicketStr / leftTicketStr / plans）里的 ',' '_' '@' 在
// 12306 的表单协议里有语法含义，必须走 Encoded 原样输出。
void RequestParamsTest::encodedValueKeepsProtocolSeparators()
{
    core::RequestParams params;
    const QString ticket = QStringLiteral("1,0,1,%E5%BC%A0%E4%B8%89,1,110101199001011234,张三_");
    params.put(QStringLiteral("passengerTicketStr"), core::Encoded(ticket));
    QCOMPARE(params.toString(),
             QStringLiteral("passengerTicketStr=1,0,1,%E5%BC%A0%E4%B8%89,1,110101199001011234,张三_"));
}

// 查询回包的 secretStr 是 percent-encoded（%2B/%2F/%0A）。若直接 put()，
// encodeValue() 会把 '%' 再编成 '%25'，服务端解出字面量 %2B，业务层会以
// "提交失败，请重试..." 拒绝。提交前必须先 fromPercentEncoding 还原，
// 再由 put() 编一次——网页端 decodeURIComponent 后提交就是这个语义。
void RequestParamsTest::preEncodedTokenIsDecodedBeforePut()
{
    const QString fromQuery = QStringLiteral("ab%2Bcd%2Fef%3D%0Agh");
    core::RequestParams params;
    params.put(QStringLiteral("secretStr"),
               QUrl::fromPercentEncoding(fromQuery.toUtf8()));
    QCOMPARE(params.toString(), QStringLiteral("secretStr=ab%2Bcd%2Fef%3D%0Agh"));
}

// 上游若返回未编码的凭证，fromPercentEncoding 必须是 no-op，
// 保证同一段提交代码对两种返回形态都成立。
void RequestParamsTest::plainTokenSurvivesDecodeBeforePut()
{
    const QString plain = QStringLiteral("abc+def/ghi=");
    core::RequestParams params;
    params.put(QStringLiteral("secretStr"),
               QUrl::fromPercentEncoding(plain.toUtf8()));
    QCOMPARE(params.toString(), QStringLiteral("secretStr=abc%2Bdef%2Fghi%3D"));
}

// getQueueCount 的 train_date 是完整日期串（含空格、冒号、中文括号），
// 必须原样交给 put() 编一次。失效场景：手工拼 %3A/%2B/%...，put() 再把 '%'
// 编成 '%25'，服务端解出 %253A 字面量、日期解析失败 →「系统忙」。
// C locale 保证星期/月是英文缩写，与 12306 期望一致。
void RequestParamsTest::trainDateIsEncodedExactlyOnce()
{
    const QString dateStr =
        QLocale(QLocale::C).toString(QDate(2026, 12, 19), QStringLiteral("ddd MMM dd yyyy")) +
        QStringLiteral(" 00:00:00 GMT+0800 (中国标准时间)");
    QCOMPARE(dateStr, QStringLiteral("Sat Dec 19 2026 00:00:00 GMT+0800 (中国标准时间)"));

    core::RequestParams params;
    params.put(QStringLiteral("train_date"), dateStr);
    QCOMPARE(params.toString(),
             QStringLiteral("train_date=Sat%20Dec%2019%202026%2000%3A00%3A00%20GMT%2B0800%20"
                            "%28%E4%B8%AD%E5%9B%BD%E6%A0%87%E5%87%86%E6%97%B6%E9%97%B4%29"));
    QVERIFY(!params.toString().contains(QStringLiteral("%25")));
}

// 序列化是只读操作：调用两次不会像旧 finish() 那样把最后一个字符吃掉，
// 也不会修改参数表本身。
void RequestParamsTest::repeatedSerializationDoesNotMutate()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    const QString first = params.toString();
    const QString second = params.toString();
    QCOMPARE(first, second);
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    QCOMPARE(params.toString(), QStringLiteral("a=1&b=2"));
}

QTEST_APPLESS_MAIN(RequestParamsTest)

#include "tst_request_params.moc"
