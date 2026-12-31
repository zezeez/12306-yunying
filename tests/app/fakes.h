#ifndef TESTS_APP_FAKES_H
#define TESTS_APP_FAKES_H

// 无 GUI 的 flow 测试替身：只记录调用，不碰网络、不碰任何控件。
#include "app/services/iupgradecontroller.h"
#include "net/contracts/ifrozentrainservice.h"
#include "net/contracts/isaletimeservice.h"
#include "net/contracts/ipassengerservice.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iorderflowservice.h"
#include "net/contracts/iqueryservice.h"

#include <QList>
#include <QThread>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/domain/train_identify_key.h"

class FakeLoginService : public ILoginService
{
public:
    int logoutCalls = 0;
    int loginConfCalls = 0;
    int sessionLostCalls = 0;
    // R2-P0-01：记录 reportSessionLost 实际执行线程，供跨线程验收断言。
    QThread *lastSessionLostThread = nullptr;
    int pauseQrPollingCalls = 0;
    int resumeQrPollingCalls = 0;
    int exitQrPollingCalls = 0;

    void initLoginCookie() override {}
    void getLoginConf() override { ++loginConfCalls; }
    // 测试在界面线程显式回包，避免依赖网络线程时序。
    void emitLoginConf(bool isLogin) { emit loginConfProbed(isLogin); }
    // A3：模拟登录状态机拒绝探测入口。
    void emitLoginProbeRejected() { emit loginProbeRejected(); }
    // F29：模拟探测失败（HTTP/空数据），与 emitLoginConf(false) 明确分开。
    void emitLoginProbeFailed(const QString &text)
    {
        emit loginProbeFailed(core::FeedbackMessage{text, core::FeedbackSeverity::Error, true});
    }
    void reportSessionLost() override
    {
        lastSessionLostThread = QThread::currentThread();
        ++sessionLostCalls;
    }
    void onLogin() override {}
    void onSmsVerificationLogin(const QString &) override {}
    void createQrCode() override {}
    void pauseQrPolling() override { ++pauseQrPollingCalls; }
    void resumeQrPolling() override { ++resumeQrPollingCalls; }
    void exitQrPolling() override { ++exitQrPollingCalls; }
    void sendSmsRequest(const QString &) override {}
    void logout() override { ++logoutCalls; }
    core::loginflow::LoginFlowState loginFlowState() const override
    {
        return core::loginflow::LoginIdle;
    }
};

class FakeOrderFlowService : public IOrderFlowService
{
public:
    int snapshotCalls = 0;
    int stopCalls = 0;
    QList<QString> lastSeats;
    QSet<core::TrainIdentifyKey> lastTrains;

    void setSelectedPassengerNames(const QStringList &) override {}
    void setSelectedPassengerItems(const QList<core::Passenger> &) override {}
    void setCandidateSelectionSnapshot(const QList<QString> &seatTypes,
                                       const QSet<core::TrainIdentifyKey> &trains) override
    {
        ++snapshotCalls;
        lastSeats = seatTypes;
        lastTrains = trains;
    }
    void stopTicketFlows() override { ++stopCalls; }
    void submitFromQuery(const SubmitTicketDraft &, QChar, const QString &, int, int, int) override {}
    void addCandidateSeatType(QChar) override {}
    void candidateEntry(const CandidateDateInfo &) override {}
    // 默认 Idle：既有测试不受影响；需要验证成功后分流时显式设置。
    core::orderflow::OrderFlowState orderStateValue = core::orderflow::OrderFlowIdle;
    core::orderflow::CandidateFlowState candidateStateValue = core::orderflow::CandidateFlowIdle;
    core::orderflow::OrderFlowState orderState() const override { return orderStateValue; }
    core::orderflow::CandidateFlowState candidateState() const override { return candidateStateValue; }
    bool isBusy() const override { return false; }
};

class FakeQueryService : public IQueryService
{
public:
    int stopStationCalls = 0;
    int cancelCalls = 0;
    QList<QString> lastArgs;
    QUERYTYPE lastType = QUERYTYPE(0);

    void leftTicketInit() override {}
    void preconnectTicketHost() override {}
    void queryTicket(const core::analysis::AnalysisRequest &) override {}
    bool tryBeginTicketQuery() override { return true; }
    void cancelTicketQuery() override { ++cancelCalls; }
    bool isTicketQueryInFlight() const override { return false; }
    void queryTrainStopStation(const QList<QString> &args, QUERYTYPE type) override
    {
        ++stopStationCalls;
        lastArgs = args;
        lastType = type;
    }
    void restartMidStationQuery(const QList<core::TrainIdentifyKey> &, const QMap<QString, QString> &,
                                const QList<QString> &, int) override {}
};

// 冻结车次子域（IFrozenTrainService）的测试替身：与 FakeQueryService 分开，
// 对应接口拆分后的独立代理。
class FakeFrozenTrainService : public IFrozenTrainService
{
public:
    void requestFrozenTrainSnapshot() override { ++frozenSnapshotRequests; }
    void removeFrozenTrains(const QList<core::TrainIdentifyKey> &keys) override
    {
        frozenRemovedKeys.append(keys);
    }
    void clearFrozenTrains() override { ++frozenClearCalls; }

    int frozenSnapshotRequests = 0;
    QList<core::TrainIdentifyKey> frozenRemovedKeys;
    int frozenClearCalls = 0;
};

// 起售时间子域（ISaleTimeService）的测试替身。
class FakeSaleTimeService : public ISaleTimeService
{
public:
    quint64 lastScNameGeneration = 0;
    quint64 lastCatalogGeneration = 0;
    quint64 lastLcTimeGeneration = 0;
    QString lastLcTimeCode;
    void queryScName(const QString &, quint64 generation) override
    {
        lastScNameGeneration = generation;
    }
    void queryAllCacheSaleTime(quint64 generation) override
    {
        lastCatalogGeneration = generation;
    }
    void queryLcTime(const QString &staCode, const QString &, quint64 generation) override
    {
        lastLcTimeCode = staCode;
        lastLcTimeGeneration = generation;
    }
};

// 乘车人名册子域（IPassengerService）的测试替身。
class FakePassengerService : public IPassengerService
{
public:
    int getPassengerInfoCalls = 0;
    void getPassengerInfo() override { ++getPassengerInfoCalls; }
};

class FakeUpgradeController : public IUpgradeController
{
public:
    int prepareCalls = 0;
    int wireCalls = 0;
    QString newVersion;
    QString url;
    QString sha256;
    // 清单是否通过校验：默认放行，需要测拒绝路径时置 false。
    bool manifestOk = true;
    mutable int manifestChecks = 0;

    void wireServiceEvents() override { ++wireCalls; }
    void setNewVersion(const QString &ver) override { newVersion = ver; }
    void setUpgradeUrl(const QString &value) override { url = value; }
    void setExpectedSha256(const QString &hash) override { sha256 = hash; }
    void prepareUpgrade() override { ++prepareCalls; }
    bool manifestAcceptable(const QString &, const QString &) const override
    {
        ++manifestChecks;
        return manifestOk;
    }
};

#endif // TESTS_APP_FAKES_H
