#include "app/presentation/grabcontroller.h"

#include <QDateTime>
#include <QPointer>
#include <QRandomGenerator>
#include <QTime>
#include <QTimer>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <climits>
#include <random>

#include "app/state/selectionmodel.h"
#include "core/config/appconfig.h"
#include "core/log/log_bus.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"
#include "core/domain/user_config.h"
#include "core/domain/grab_setting.h"
#include "core/domain/grab_fixed_time.h"
#include "core/domain/train_description.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iorderflowservice.h"

namespace app {

namespace {

// 定时抢票到点排程：每段最多 1 秒，用来在等待期间持续比较墙钟与单调时钟，
// 及时发现 NTP 校时等系统时间跳变并重排。
constexpr qint64 kPendingClockCheckMs = 1000;
// 墙钟与单调时钟的偏差超过该阈值才视为系统时钟被改动；正常调度抖动只有几毫秒。
constexpr qint64 kClockJumpThresholdMs = 100;
// 开售前 4 秒进入连接预热窗口： 时连接缓存仍然新鲜（Qt 默认空闲 120s 回收）。
constexpr qint64 kPreconnectLeadMs = 4000;
// 开抢前 2 分钟做一次登录态预警探测：发现未登录时用户还来得及补登录。
constexpr qint64 kLoginCheckLeadMs = 2 * 60 * 1000LL;
// 定时抢票优化的最大提前量：避免异常大的平均 RTT 把首轮查询推得过早。
constexpr qint64 kMaxEarlyLeadMs = 3000;

} // namespace

GrabController::GrabController(net::NetworkExecutor *executor, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                               core::LogBus *log, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_log(log)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_selection(selection)
{
    // 登录态不在抢票到点时阻断式探测：5 分钟保活定时器持续维护登录态；定时排队
    // 期间额外在距开抢 2 分钟时预警式探测一次，给足补登录时间；即使失效，
    // 下单/候补流程第一步（requestCheckUser / chechFace）也会要求重新登录。
    m_queryTimer = new QTimer(this);
    m_queryTimer->setSingleShot(true);
    // 兜底节拍：本轮若已结算则由 onRoundFinished() 负责重排；若到期仍未结算
    // （慢回包/弱网），不另起一拍把周期拖成 2×interval，继续等待结算后立刻补拍。
    connect(m_queryTimer, &QTimer::timeout, this, [this]() {
        if (!m_roundAwaitingFinish) {
            doGrabTicket();
        }
    });

    m_fixedTimer = new QTimer(this);
    m_fixedTimer->setSingleShot(true);
    // 默认 CoarseTimer 在 Windows 长间隔下会被 Qt 降级为整秒取整并可合并到最多
    // 晚约 1 秒；到点唤醒必须用 PreciseTimer，等待时长本身由单调时钟计算。
    m_fixedTimer->setTimerType(Qt::PreciseTimer);
    connect(m_fixedTimer, &QTimer::timeout, this, [this]() {
        m_fixedTimer->stop();
        if (m_state != GrabState::Pending) {
            return;
        }
        const QDateTime now = QDateTime::currentDateTime();
        const qint64 elapsedMs = m_pendingClock.isValid() ? m_pendingClock.elapsed() : 0;
        qint64 remainingMs = m_pendingRemainingMs - elapsedMs;
        // 等待期间系统时间被前拨/后拨：以墙钟目标为准重置单调锚点，
        // 避免纯单调时钟在 NTP 校时后早到/晚到，也避免直接提前触发。
        const qint64 wallDriftMs = m_pendingWallAnchor.msecsTo(now) - elapsedMs;
        if (qAbs(wallDriftMs) > kClockJumpThresholdMs) {
            remainingMs = now.msecsTo(m_pendingTriggerAt);
            if (remainingMs > 0) {
                reanchorPendingWait(now, remainingMs);
                armFixedTimer();
                armPendingWindowChecks(remainingMs);
                return;
            }
        } else if (remainingMs <= 0) {
            // 单调时钟到点但墙钟尚未到（容差内的小幅偏差）：不提前触发，按墙钟续等。
            const qint64 wallRemainingMs = now.msecsTo(m_pendingTriggerAt);
            if (wallRemainingMs > 0) {
                reanchorPendingWait(now, wallRemainingMs);
                armFixedTimer();
                armPendingWindowChecks(wallRemainingMs);
                return;
            }
        }
        if (remainingMs > 0) {
            armFixedTimer();
            armPendingWindowChecks(remainingMs);
            return;
        }
        // 到点先让界面重校验条件；若界面在回调里 stopGrab()，这里立即收口。
        emit beforeGrabEntered();
        if (m_state != GrabState::Pending) {
            return;
        }
        // 排队到点直接进入抓票：登录态由 5 分钟保活与开抢前 2 分钟的预警探测
        // 维护，失效时下单/候补流程第一步（requestCheckUser / chechFace）也会要求重新登录。
        emit pendingStateChanged(false);
        enterGrabMode();
    });

    m_progressTimer = new QTimer(this);
    connect(m_progressTimer, &QTimer::timeout, this, [this]() {
        emit progressStepRequested(m_interval >> 3);
    });

    m_skipMaintenanceTimer = new QTimer(this);
    m_skipMaintenanceTimer->setSingleShot(true);
    connect(m_skipMaintenanceTimer, &QTimer::timeout, this, [this]() {
        // 维护窗口只做维护：停掉这一轮；只有确实停掉活跃抢票才重新挂避让计时。
        // 失效场景：在这里调 toggle()，后台 tick 因此获得了「从停止翻成启动」的
        // 能力：第一次触发是停止，4 小时后再次触发就变成了启动。
        const bool wasActive = isActive();
        stop();
        const QString reason = tr("已进入 12306 维护时段，抢票已暂停，请稍后重新开始");
        postLog(reason);
        emit maintenanceStopped(reason);
        if (wasActive) {
            // 12306 每日 23:30 后维护，避开后按 4 小时重新计时。
            m_skipMaintenanceTimer->setInterval(60 * 60 * 4 * 1000);
            m_skipMaintenanceTimer->start();
        }
    });
}

void GrabController::toggle()
{
    // 界面入口只有一个语义：空闲就开始，否则就是停。
    // 启动与停止各自幂等，后台回调只调 stop()/start()，不会反向翻转状态。
    if (m_state == GrabState::Idle) {
        start();
    } else {
        stop();
    }
}

void GrabController::start()
{
    // 幂等：已经在跑（或已排队）就不再重复触发确认框。
    if (m_state != GrabState::Idle) {
        return;
    }
    // 确认条挂起期间不重复提问。标志收敛到 ConfirmationState；
    // 覆盖/隐藏确认条的路径由 MainWindow 调 rejectPendingConfirmation() 结算。
    if (m_confirmation == ConfirmationState::Pending) {
        emit confirmationPendingNotice();
        return;
    }
    QStringList fields;
    QString message;
    if (!validateSelection(&fields, &message)) {
        postLog(message);
        emit validationFailedMulti(fields, message);
        return;
    }

    m_confirmation = ConfirmationState::Pending;
    QPointer<GrabController> guard(this);
    emit confirmationRequested(tr("确认信息"), grabPromptHtml(), FlowPromptStyle::Question, [guard](bool yes) {
        if (!guard) {
            return;
        }
        guard->m_confirmation = yes ? ConfirmationState::Accepted : ConfirmationState::Rejected;
        if (yes) {
            guard->startAfterConfirmation();
        }
    });
}

void GrabController::startAfterConfirmation()
{
    // 定时抢票：先排队，到点再真正开始抓。
    if (scheduleFixedTime()) {
        m_state = GrabState::Pending;
        emit pendingStateChanged(true);
        armPendingWindowChecks(m_pendingRemainingMs - m_pendingClock.elapsed());
        return;
    }
    if ((*m_config).grabSetting.fixedTimeGrab) {
        // 目标时间非法或已过去：绝不能退化成"立即开抢"，必须给出可见错误并阻止启动。
        const QString message = tr("定时抢票的目标时间无效或已过去，请重新设置日期和时间");
        postLog(message);
        emit validationFailedMulti({QStringLiteral("time")}, message);
        return;
    }
    enterGrabMode();
}

bool GrabController::scheduleFixedTime()
{
    const GrabTicketSetting &setting = (*m_config).grabSetting;
    if (!setting.fixedTimeGrab) {
        return false;
    }
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime end = core::grabFixedTarget(
        setting.grabTicketDate, setting.grabTicketHour,
        setting.grabTicketMinute, setting.grabTicketSecond, now);
    if (!end.isValid() || end <= now) {
        return false;
    }
    const int rttMs = averageRttMs();
    const qint64 leadMs = fixedTimeOptimizeLeadMs(rttMs);
    const QDateTime triggerAt = end.addMSecs(-leadMs);
    const qint64 remainingMs = now.msecsTo(triggerAt);
    m_pendingTarget = end;      // 记录完整目标时刻供横幅显示日期与倒计时
    m_pendingTriggerAt = triggerAt;
    m_pendingWallAnchor = now;
    m_pendingRemainingMs = remainingMs;
    m_pendingPrewarmed = false;
    m_pendingLoginChecked = false;
    m_fixedTimeLeadMs = leadMs;
    m_pendingClock.start();
    // 分段排程：单调时钟计时，每段最多 1 秒并重新核对墙钟，避免长间隔被
    // CoarseTimer 取整/合并，也避免等待期间校时后无法重排。
    armFixedTimer();
    // 按时刻触发是 fixedTimeGrab 这一件事，不碰 grab_mode：
    // 用户选的轮询节奏与本次排队时间互不覆盖。
    if (leadMs > 0) {
        postLog(_("定时抢票已排队，触发时间%1；按平均 RTT %2 ms 提前 %3 ms 发起首轮查询；刷票模式保持不变")
                            .arg(end.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
                            .arg(rttMs).arg(leadMs));
    } else {
        postLog(_("定时抢票已排队，触发时间%1；刷票模式保持不变")
                            .arg(end.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    }
    return true;
}

QDateTime GrabController::pendingTarget() const
{
    return m_state == GrabState::Pending ? m_pendingTarget : QDateTime();
}

int GrabController::pendingRemainingSecs() const
{
    if (m_state != GrabState::Pending || !m_pendingTarget.isValid()
        || !m_pendingClock.isValid()) {
        return 0;
    }
    // 与 m_fixedTimer 同源的单调时钟剩余时间，校时后不会忽大忽小。
    return qMax(0LL, (m_pendingRemainingMs - m_pendingClock.elapsed()) / 1000);
}

QString GrabController::nextPollText() const
{
    if (m_state != GrabState::Grabbing) {
        return QString();
    }
    if ((*m_config).grabSetting.grabMode == ERANDOM) {
        return tr("2–6s 后");
    }
    const int remainingMs = m_queryTimer->isActive()
        ? m_queryTimer->remainingTime()
        : qMax(0, m_interval - static_cast<int>(m_roundClock.elapsed()));
    return tr("约 %1s 后").arg(qMax(0, (remainingMs + 999) / 1000));
}

bool GrabController::validateSelection(QStringList *missingFields, QString *message) const
{
    const UserConfig &uc = (*m_config).getUserConfig();
    struct Missing {
        const char *field;
        QString label;
    };
    QList<Missing> missing;
    if (uc.staFromCode.isEmpty()) {
        missing.append({"from", _("出发站")});
    }
    if (uc.staToName.isEmpty()) {
        missing.append({"to", _("到达站")});
    }
    if (m_selection->passengers().isEmpty()) {
        missing.append({"passenger", _("乘车人")});
    }
    if (m_selection->trainList().isEmpty()) {
        missing.append({"train", _("车次")});
    }
    if (m_selection->seatTypes().isEmpty()) {
        missing.append({"seat", _("席别")});
    }
    QStringList fields;
    QStringList labels;
    for (const Missing &m : missing) {
        fields.append(QString::fromLatin1(m.field));
        labels.append(m.label);
    }
    if (missingFields != nullptr) {
        *missingFields = fields;
    }
    if (message != nullptr) {
        *message = fields.isEmpty()
            ? QString()
            : tr("开始抢票前还差 %1 项：%2").arg(labels.size()).arg(labels.join(_("、")));
    }
    return fields.isEmpty();
}

void GrabController::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

void GrabController::rejectPendingConfirmation()
{
    // 确认条被覆盖/隐藏时结算挂起状态。回调已在 emit 侧持有 guard，
    // 这里只把控制器状态复位，使下一次 start() 能重新走确认流程。
    if (m_confirmation == ConfirmationState::Pending) {
        m_confirmation = ConfirmationState::Rejected;
    }
}

void GrabController::stop()
{
    // 任何停止路径都要结算挂起的确认标志，避免本次运行抢票入口失效。
    rejectPendingConfirmation();
    // 幂等：空闲时什么都不做。
    if (m_state == GrabState::Idle) {
        return;
    }
    if (m_state == GrabState::Pending) {
        // 还没进入抓票：只需要撤掉定时器，不必去停网络流程。
        m_state = GrabState::Idle;
        if (m_fixedTimer->isActive()) {
            m_fixedTimer->stop();
        }
        m_pendingClock.invalidate();
        m_pendingRemainingMs = 0;
        m_pendingPrewarmed = false;
        m_pendingLoginChecked = false;
        m_fixedTimeLeadMs = 0;
        m_earlyFirstQueryPending = false;
        m_earlyRetryRequested = false;
        m_earlyRetryUsed = false;
        emit pendingStateChanged(false);
        return;
    }
    m_state = GrabState::Idle;
    exitGrabMode();
}

void GrabController::stopGrab()
{
    stop();
}

void GrabController::startGrab()
{
    start();
}

void GrabController::publishSelectionSnapshot()
{
    // 选择在真正开始抓票这一刻一次性投递：乘车人、席别与车次必须是同一份。
    // 定时抢票的待触发窗口里用户可能改过选择——那一刻投递出去的必须是
    // 同一份选择，不会出现「新乘客配旧席别」。
    const QList<QString> candidateSeats = m_selection->seatTypes();
    const QSet<core::TrainIdentifyKey> candidateTrains = m_selection->trainSet();
    const QStringList passengers = m_selection->passengers();
    const QList<core::Passenger> passengerItems = m_selection->passengerItems();
    m_executor->post([orderFlow = m_orderFlow, candidateSeats, candidateTrains, passengers,
                      passengerItems]() {
        orderFlow->setCandidateSelectionSnapshot(candidateSeats, candidateTrains);
        orderFlow->setSelectedPassengerNames(passengers);
        orderFlow->setSelectedPassengerItems(passengerItems);
    });
}

void GrabController::enterGrabMode()
{
    m_state = GrabState::Grabbing;
    m_fastIntervalRounds = 0;
    m_fastIntervalFallbackNotified = false;
    m_roundAwaitingFinish = false;
    ++m_roundSeq;  // 作废上一轮抢票残留的完成驱动 singleShot
    m_pendingClock.invalidate();
    m_pendingRemainingMs = 0;
    m_pendingPrewarmed = false;
    m_pendingLoginChecked = false;
    // 只有定时优化提前发出的首轮查询才享受「未开售立即补查」。
    m_earlyFirstQueryPending = m_fixedTimeLeadMs > 0;
    m_earlyRetryRequested = false;
    m_earlyRetryUsed = false;
    m_fixedTimeLeadMs = 0;

    publishSelectionSnapshot();

    m_progressTimer->start(100);
    m_interval = 1000;

    // 维护窗口内守护函数会停表并返回 false；绝不能继续发
    // grabStateChanged(true) 让界面锁进"虚假抢票中"。
    if (!scheduleMaintenanceGuard() || m_state != GrabState::Grabbing) {
        return;
    }
    emit grabStateChanged(true);
    if (m_state != GrabState::Grabbing) {
        return;
    }
    if (m_showPriceProvider && m_showPriceProvider()) {
        // 票价显示切换只做界面收尾，延后到事件循环下一拍，不挡首轮查询。
        QTimer::singleShot(0, this, [this]() {
            if (m_state == GrabState::Grabbing) {
                emit switchPriceDisplayRequested();
            }
        });
    }
    // 进入抓票后立即发出第一轮查询（不等 1000ms 定时器首拍）；doGrabTicket
    // 会按当前刷票模式重设定时器间隔并启动后续轮询。
    doGrabTicket();
}

void GrabController::exitGrabMode()
{
    // 停止抢票必须先让在途查询轮次失效（推进代次 + cancel），
    // 否则第 N 轮回包 generation 仍相等，presenter 会按已冻结的 wantTicket
    // 重新投递 submitFromQuery/candidateEntry —— 用户点了停止仍会下单。
    // 这一步是同步的（advance+cancel 都在 GUI 线程完成），早于任何迟到回包。
    if (m_roundStopper) {
        m_roundStopper();
    }
    m_executor->post([orderFlow = m_orderFlow]() { orderFlow->stopTicketFlows(); });

    m_queryTimer->stop();
    m_progressTimer->stop();
    m_roundAwaitingFinish = false;
    ++m_roundSeq;
    m_pendingClock.invalidate();
    m_pendingRemainingMs = 0;
    m_pendingPrewarmed = false;
    m_pendingLoginChecked = false;
    m_fixedTimeLeadMs = 0;
    m_earlyFirstQueryPending = false;
    m_earlyRetryRequested = false;
    m_earlyRetryUsed = false;
    m_interval = 0;
    m_fastIntervalRounds = 0;
    m_fastIntervalFallbackNotified = false;
    if (m_skipMaintenanceTimer->isActive()) {
        m_skipMaintenanceTimer->stop();
    }

    emit grabStateChanged(false);
}

bool GrabController::scheduleMaintenanceGuard()
{
    QDateTime cur = QDateTime::currentDateTime();
    QDateTime end = cur;
    if (cur.time().hour() != 0) {
        if (cur.date().dayOfWeek() != 2) {
            end = cur.addDays(1);
            end.setTime(QTime(1, 0, 0));
        } else {
            // 周二 23:30 之后进入维护窗口，本次抓票在维护开始前停下。
            end.setTime(QTime(23, 30, 0));
        }
    } else {
        end.setTime(QTime(1, 0, 0));
    }

    qint64 interval = cur.secsTo(end);
    if (interval <= 0) {
        const QString reason = tr("当前处于 12306 维护时段，暂不启动抢票");
        postLog(reason);
        emit maintenanceStopped(reason);
        stop();
        return false;
    }
    m_skipMaintenanceTimer->setInterval(int(interval * 1000));
    m_skipMaintenanceTimer->start();
    return true;
}

void GrabController::doGrabTicket()
{
    if (m_state != GrabState::Grabbing) {
        return;
    }

    // 节奏只从配置模型读取；失效场景：读单选按钮还会反过来 setQueryTicketMode()
    // 改用户设置。这里所有分支都只读 grab_mode。
    switch ((*m_config).grabSetting.grabMode) {
    case ERANDOM: {
        std::uniform_int_distribution<int> dist(2000, 6000);
        m_interval = dist(*QRandomGenerator::global());
        break;
    }
    case EFASTINTERVAL:
        // 前 15 次 1 秒，之后本轮回落到 3 秒；计数是运行期状态，
        // 不写回 grab_mode，下次开始抢票仍按用户选的高频模式跑。
        if (m_fastIntervalRounds <= 15) {
            ++m_fastIntervalRounds;
        }
        m_interval = m_fastIntervalRounds > 15 ? 3000 : 1000;
        if (m_fastIntervalRounds > 15 && !m_fastIntervalFallbackNotified) {
            m_fastIntervalFallbackNotified = true;
            postLog(_("高频模式已连续轮询15次，本轮改按默认间隔（刷票模式未改动）"));
        }
        break;
    case ECUSTOM:
        m_interval = (*m_config).grabSetting.grabIntervalSeconds > 0
                         ? (*m_config).grabSetting.grabIntervalSeconds * 1000
                         : 1000;
        break;
    case ESHORTINTERVAL:
    default:
        m_interval = 3000;
        break;
    }

    ++m_roundSeq;
    m_roundAwaitingFinish = true;
    m_roundClock.restart();
    m_queryTimer->start(m_interval);
    m_progressTimer->setInterval(m_interval >> 3);
    emit progressMaximumChanged(m_interval);
    emit progressResetRequested();
    emit queryDue();
}

void GrabController::noteEarlyQueryNotOnSale(bool notOnSale)
{
    if (m_state != GrabState::Grabbing) {
        return;
    }
    // 只对定时优化提前发出的首轮查询补一次；标记由 onRoundFinished() 消费。
    m_earlyRetryRequested =
        m_earlyFirstQueryPending && notOnSale && !m_earlyRetryUsed;
}

void GrabController::onRoundFinished()
{
    if (m_state != GrabState::Grabbing || !m_roundAwaitingFinish) {
        return;
    }
    const quint64 seq = m_roundSeq;
    m_roundAwaitingFinish = false;
    m_queryTimer->stop();
    const bool retryEarly = m_earlyRetryRequested && !m_earlyRetryUsed;
    m_earlyRetryRequested = false;
    m_earlyFirstQueryPending = false;
    // 从本轮发起到下一轮发起至少间隔 m_interval（防封节奏不变），但不再
    // 因为等满整拍把慢回包周期翻倍成 2×interval；提前首查尚未开售时立即
    // 补一次查询（0ms，不等整拍也不额外延迟），之后恢复刷票模式节拍。
    int delayMs = qMax(0, m_interval - static_cast<int>(m_roundClock.elapsed()));
    if (retryEarly) {
        m_earlyRetryUsed = true;
        delayMs = 0;
        postLog(_("定时抢票提前首查尚未开售，立即补查一次"));
    }
    QTimer::singleShot(delayMs, this, [this, seq]() {
        if (m_state == GrabState::Grabbing && m_roundSeq == seq && !m_roundAwaitingFinish) {
            doGrabTicket();
        }
    });
}

void GrabController::armFixedTimer()
{
    if (!m_pendingClock.isValid()) {
        return;
    }
    const qint64 remainingMs = m_pendingRemainingMs - m_pendingClock.elapsed();
    if (remainingMs <= 0) {
        // 立即触发由 timeout 回调处理：start(0) 仍进入事件循环，避免同步递归。
        m_fixedTimer->start(0);
        return;
    }
    const qint64 segmentMs = qMin(remainingMs, kPendingClockCheckMs);
    m_fixedTimer->start(static_cast<int>(qMin(segmentMs, qint64(INT_MAX))));
}

void GrabController::reanchorPendingWait(const QDateTime &now, qint64 remainingMs)
{
    m_pendingWallAnchor = now;
    m_pendingRemainingMs = remainingMs;
    m_pendingClock.restart();
    if (remainingMs > kPreconnectLeadMs) {
        // 墙钟后拨把目标重新推远：旧连接可能已过空闲回收期，进入窗口后需再预热。
        m_pendingPrewarmed = false;
    }
    if (remainingMs + m_fixedTimeLeadMs > kLoginCheckLeadMs) {
        // 目标被推回 2 分钟窗口之外：允许进入窗口时再做一次登录态预警探测。
        m_pendingLoginChecked = false;
    }
}

void GrabController::maybeRequestPendingPrewarm(qint64 remainingMs)
{
    if (m_state != GrabState::Pending || m_pendingPrewarmed || remainingMs > kPreconnectLeadMs) {
        return;
    }
    m_pendingPrewarmed = true;
    emit preconnectTicketHostRequested();
}

void GrabController::maybeRequestPendingLoginCheck(qint64 remainingMs)
{
    if (m_state != GrabState::Pending || m_pendingLoginChecked) {
        return;
    }
    // remainingMs 以触发时刻（目标 - RTT 提前量）为基准，加回提前量得到距开抢的剩余。
    const qint64 remainingToTargetMs = remainingMs + m_fixedTimeLeadMs;
    if (remainingToTargetMs <= 0 || remainingToTargetMs > kLoginCheckLeadMs) {
        return;
    }
    m_pendingLoginChecked = true;
    postLog(_("距离定时抢票开抢不足 2 分钟，正在检测登录状态…"));
    emit preGrabLoginCheckRequested();
}

void GrabController::armPendingWindowChecks(qint64 remainingMs)
{
    maybeRequestPendingPrewarm(remainingMs);
    maybeRequestPendingLoginCheck(remainingMs);
}

int GrabController::averageRttMs() const
{
    return m_averageRttProvider ? qMax(0, m_averageRttProvider()) : 0;
}

qint64 GrabController::fixedTimeOptimizeLeadMs(int rttMs) const
{
    const GrabTicketSetting &setting = (*m_config).grabSetting;
    if (rttMs <= 0 || setting.fixedTimeOptimize == EGRABTIMEOPTIMIZENONE) {
        return 0;
    }
    const qint64 divisor = setting.fixedTimeOptimize == EGRABTIMEOPTIMIZEQUARTERRTT ? 4 : 2;
    return qMin<qint64>(kMaxEarlyLeadMs, static_cast<qint64>(rttMs) / divisor);
}

QString GrabController::grabPromptHtml() const
{
    QString prompt;
    prompt += _("候补：");
    if ((*m_config).candidateSetting.isCandidate) {
        prompt += _("<b>已启用</b><br>");
    } else {
        prompt += _("未启用<br>");
    }
    prompt += _("定时抢票：");
    if ((*m_config).grabSetting.fixedTimeGrab) {
        const GrabTicketSetting &gs = (*m_config).grabSetting;
        const QDateTime target = core::grabFixedTarget(
            gs.grabTicketDate, gs.grabTicketHour, gs.grabTicketMinute, gs.grabTicketSecond,
            QDateTime::currentDateTime());
        if (!target.isValid() || target <= QDateTime::currentDateTime()) {
            prompt += _("<b>目标时间已过期，请先在设置中重新选择</b><br><br>");
        } else {
            // 确认栏只展示规范化后的完整日期时刻，绝不拼接 "0 HH:MM:SS" 之类的原始值。
            prompt += _("<b>%1</b><br><br>")
                          .arg(target.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        }
    } else {
        prompt += _("未启用<br><br>");
    }

    // 确认栏是 RichText，所有插值字段必须 toHtmlEscaped()；车次直接复用
    // 与选择面板一致的纯文本摘要 core::trainKeyText（不删括号、不用 trainLabelBody）。
    prompt += tr("日期：%1<br>").arg((*m_config).userConfig.tourDate.toHtmlEscaped());
    prompt += tr("出发：%1<br>").arg((*m_config).userConfig.staFromName.toHtmlEscaped());
    prompt += tr("到达：%1<br><br>").arg((*m_config).userConfig.staToName.toHtmlEscaped());

    const QList<QString> &passengers = m_selection->passengers();
    prompt += tr("乘车人：%1").arg(passengers.join(tr("、")).toHtmlEscaped());

    const QList<QString> &seatType = m_selection->seatTypes();
    prompt += tr("<br>席别：%1").arg(seatType.join(tr("、")).toHtmlEscaped());

    const QList<core::TrainIdentifyKey> &train = m_selection->trainList();
    const int count = static_cast<int>(qMin(train.size(), 50));
    QStringList trainSummaries;
    trainSummaries.reserve(count);
    for (int i = 0; i < count; i++) {
        // 车次身份是结构化的，可读文本由 core 生成：自带完整括号，与 selectionpanel 共享。
        trainSummaries.append(core::trainKeyText(train[i]));
    }
    QString trainLine = trainSummaries.join(tr("、"));
    if (count < train.size()) {
        if (!trainLine.isEmpty()) {
            trainLine += tr("、");
        }
        trainLine += tr("…（更多已隐藏）");
    }
    prompt += tr("<br>车次：%1<br>").arg(trainLine.toHtmlEscaped());
    return prompt;
}

} // namespace app
