#include <QtTest/QtTest>

#include "core/net/request_params.h"

// RequestParams 是组装 12306 表单体的唯一入口：拼接顺序、结尾的 & 与 finish() 的
// 截断直接决定请求能不能被服务器接受，所以单独测一遍。
class RequestParamsTest : public QObject
{
    Q_OBJECT

private slots:
    void emptyByDefault();
    void appendsPairsWithSeparator();
    void finishTrimsTrailingSeparator();
    void finishIsStableOnEmpty();
    void keepsEmptyValues();
    void keysOnlyExposesNames();
    void keysSurviveFinish();
};

void RequestParamsTest::emptyByDefault()
{
    core::RequestParams params;
    QVERIFY(params.isEmpty());
    QVERIFY(params.get().isEmpty());
}

void RequestParamsTest::appendsPairsWithSeparator()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    QCOMPARE(params.get(), QStringLiteral("a=1&b=2&"));
    QVERIFY(!params.isEmpty());
}

void RequestParamsTest::finishTrimsTrailingSeparator()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    params.finish();
    QCOMPARE(params.get(), QStringLiteral("a=1&b=2"));
    // finish() 幂等：重复调用不能继续截断，把最后一个值吃掉。
    params.finish();
    QCOMPARE(params.get(), QStringLiteral("a=1&b=2"));
}

void RequestParamsTest::finishIsStableOnEmpty()
{
    core::RequestParams params;
    params.finish();
    QVERIFY(params.isEmpty());
}

void RequestParamsTest::keepsEmptyValues()
{
    core::RequestParams params;
    params.put(QStringLiteral("empty"), QString());
    QCOMPARE(params.get(), QStringLiteral("empty=&"));
}

QTEST_APPLESS_MAIN(RequestParamsTest)

#include "tst_request_params.moc"

void RequestParamsTest::keysOnlyExposesNames()
{
    core::RequestParams params;
    params.put(QStringLiteral("passengerInfo"),
               QStringLiteral("1%23%E5%BC%A0%E4%B8%89%231%23110101199001011234"));
    params.put(QStringLiteral("_json_att"), QString());
    QCOMPARE(params.keys(), (QStringList{QStringLiteral("passengerInfo"), QStringLiteral("_json_att")}));
}

void RequestParamsTest::keysSurviveFinish()
{
    core::RequestParams params;
    params.put(QStringLiteral("a"), QStringLiteral("1"));
    params.put(QStringLiteral("b"), QStringLiteral("2"));
    params.finish();
    QCOMPARE(params.keys(), (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
}
