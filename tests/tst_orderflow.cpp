#include <QtTest>

#include "core/orderflow/orderflow.h"

class OrderFlowTest : public QObject
{
    Q_OBJECT

private slots:
    void acceptsOrderLifecycle();
    void rejectsInvalidOrderTransition();
    void orderHandlerSelectsNextState();
    void acceptsCandidateQueuePolling();
    void candidateHandlerSelectsNextState();
};

void OrderFlowTest::acceptsOrderLifecycle()
{
    app::OrderFlow flow;

    QVERIFY(flow.transition(app::OrderFlowCheckingUser));
    QVERIFY(flow.transition(app::OrderFlowSubmitting));
    QVERIFY(flow.transition(app::OrderFlowInitializing));
    QVERIFY(flow.transition(app::OrderFlowCheckingOrder));
    QVERIFY(flow.transition(app::OrderFlowConfirming));
    QVERIFY(flow.transition(app::OrderFlowSucceeded));
    QCOMPARE(flow.state(), app::OrderFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::rejectsInvalidOrderTransition()
{
    app::OrderFlow flow;

    QVERIFY(!flow.transition(app::OrderFlowConfirming));
    QCOMPARE(flow.state(), app::OrderFlowIdle);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::orderHandlerSelectsNextState()
{
    app::OrderFlow flow;
    QVERIFY(flow.transition(app::OrderFlowCheckingUser));
    QVERIFY(flow.transition(app::OrderFlowSubmitting));
    QVERIFY(flow.transition(app::OrderFlowInitializing));
    QVERIFY(flow.transition(app::OrderFlowCheckingOrder));

    bool handled = false;
    QVERIFY(flow.setTransitionHandler(
        app::OrderFlowCheckingOrder, app::OrderFlowCheckingQueue,
        [&handled] {
            handled = true;
            return app::OrderFlowConfirming;
        }));
    QVERIFY(flow.transition(app::OrderFlowCheckingQueue));
    QVERIFY(handled);
    QCOMPARE(flow.state(), app::OrderFlowConfirming);

    QVERIFY(flow.setTransitionHandler(
        app::OrderFlowConfirming, app::OrderFlowWaitingQueue,
        [] { return app::OrderFlowIdle; }));
    QVERIFY(!flow.transition(app::OrderFlowWaitingQueue));
    QCOMPARE(flow.state(), app::OrderFlowConfirming);
}

void OrderFlowTest::acceptsCandidateQueuePolling()
{
    app::CandidateFlow flow;

    QVERIFY(flow.transition(app::CandidateFlowCheckingFace));
    QVERIFY(flow.transition(app::CandidateFlowSubmitting));
    QVERIFY(flow.transition(app::CandidateFlowInitializingPassengers));
    QVERIFY(flow.transition(app::CandidateFlowCheckingQueue));
    QVERIFY(flow.transition(app::CandidateFlowConfirming));
    QVERIFY(flow.transition(app::CandidateFlowWaitingQueue));
    QVERIFY(flow.transition(app::CandidateFlowWaitingQueue));
    QVERIFY(flow.transition(app::CandidateFlowSucceeded));
    QCOMPARE(flow.state(), app::CandidateFlowSucceeded);
    QVERIFY(!flow.isActive());
}

void OrderFlowTest::candidateHandlerSelectsNextState()
{
    app::CandidateFlow flow;
    QVERIFY(flow.transition(app::CandidateFlowCheckingFace));
    QVERIFY(flow.transition(app::CandidateFlowSubmitting));
    QVERIFY(flow.transition(app::CandidateFlowInitializingPassengers));
    QVERIFY(flow.transition(app::CandidateFlowCheckingQueue));

    bool handled = false;
    QVERIFY(flow.setTransitionHandler(
        app::CandidateFlowCheckingQueue, app::CandidateFlowWaitingDiffDate,
        [&handled] {
            handled = true;
            return app::CandidateFlowConfirming;
        }));
    QVERIFY(flow.transition(app::CandidateFlowWaitingDiffDate));
    QVERIFY(handled);
    QCOMPARE(flow.state(), app::CandidateFlowConfirming);
}

QTEST_APPLESS_MAIN(OrderFlowTest)

#include "tst_orderflow.moc"
