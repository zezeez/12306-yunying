#include <QtTest/QtTest>

#include "core/net/request_params.h"

// RequestParams 是组装 12306 表单体的唯一入口。这里固定三件事：
//   1. 拼接顺序与分隔符；
//   2. 序列化一次成型（没有尾随 '&'，也不需要调用方记得 finish()）；
//   3. Encoded 值原样输出，Raw 值不二次编码。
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
    void rawValueKeepsProtocolSeparators();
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
               QStringLiteral("1%23%E5%BC%A0%E4%B8%89%231%23110101199001011234"));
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

// 结构串（passengerTicketStr / leftTicketStr / plans）里的 ',' '_' '@' 在
// 12306 的表单协议里有语法含义，Raw 路径必须原样输出。
void RequestParamsTest::rawValueKeepsProtocolSeparators()
{
    core::RequestParams params;
    const QString ticket = QStringLiteral("1,0,1,%E5%BC%A0%E4%B8%89,1,110101199001011234,张三_");
    params.put(QStringLiteral("passengerTicketStr"), ticket);
    QCOMPARE(params.toString(),
             QStringLiteral("passengerTicketStr=1,0,1,%E5%BC%A0%E4%B8%89,1,110101199001011234,张三_"));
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
