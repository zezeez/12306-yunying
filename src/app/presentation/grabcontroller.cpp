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
#include "core/domain/train_description.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iorderflowservice.h"

namespace app {

GrabController::GrabController(net::NetworkExecutor *executor, ILoginService *login, IOrderFlowService *orderFlow, const ConfigData *config, SelectionModel *selection,
                               core::LogBus *log, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_login(login)
    , m_log(log)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_selection(selection)
{
    // 登录探测回包是异步的：只有 WaitingLogin 状态下的回包才属于本控制器，
    // 避免把启动时的那次探测误当成"定时到点后的确认"。
    connect(m_login, &ILoginService::loginConfProbed,
            this, &GrabController::onLoginConfProbed);
    // F29：探测失败是独立事实，不并入"未登录"，但同样要脱离 WaitingLogin。
    connect(m_login, &ILoginService::loginProbeFailed,
            this, &GrabController::onLoginProbeFailed);
    // A3：状态机拒绝探测入口时立即回事实，避免 WaitingLogin 永久等待。
    connect(m_login, &ILoginService::loginProbeRejected,
            this, &GrabController::onLoginProbeRejected);

    // A3：登录探测超时兜底。单次触发；每次启动探测都重启并递增代次。
    m_loginProbeTimer = new QTimer(this);
    m_loginProbeTimer->setSingleShot(true);
    m_loginProbeTimer->setInterval(10000);
    connect(m_loginProbeTimer, &QTimer::timeout,
            this, &GrabController::onLoginProbeTimeout);

    m_queryTimer = new QTimer(this);
    m_queryTimer->setInterval(1000);
    connect(m_queryTimer, &QTimer::timeout, this, &GrabController::doGrabTicket);

    m_fixedTimer = new QTimer(this);
    m_fixedTimer->setSingleShot(true);
    connect(m_fixedTimer, &QTimer::timeout, this, [this]() {
        m_fixedTimer->stop();
        if (m_state != GrabState::Pending) {
            return;
        }
        // 排队到点：和手动启动走同一个 preflight，先探测登录态。
        // 过去这里直接 enterGrabMode()，未登录时首个查询会拿到 sessionExpired，
        // 用户看到的是"排了一晚上，到点什么都没发生"。
        emit pendingStateChanged(false);
        beginGrabWithLoginProbe();
    });

    m_progressTimer = new QTimer(this);
    connect(m_progressTimer, &QTimer::timeout, this, [this]() {
        emit progressStepRequested(m_interval >> 3);
    });

    m_skipMaintenanceTimer = new QTimer(this);
    m_skipMaintenanceTimer->setSingleShot(true);
    connect(m_skipMaintenanceTimer, &QTimer::timeout, this, [this]() {
        // 维护窗口只做维护：停掉这一轮并把避让计时重新挂上。
        // 旧实现在这里调 toggle()，后台 tick 因此获得了「从停止翻成启动」的
        // 能力：第一次触发是停止，4 小时后再次触发就变成了启动。
        stop();
        // 12306 每日 23:30 后维护，避开后按 4 小时重新计时。
        m_skipMaintenanceTimer->setInterval(60 * 60 * 4 * 1000);
        m_skipMaintenanceTimer->start();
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
    // P1-4：确认条挂起期间不重复提问。标志收敛到 ConfirmationState；
    // 覆盖/隐藏确认条的路径由 MainWindow 调 rejectPendingConfirmation() 结算。
    if (m_confirmation == ConfirmationState::Pending) {
        return;
    }
    // 校验失败不再只写日志：同时发一个带字段标识的信号，主窗口据此在对应
    // 区域高亮并聚焦，用户不必从日志里翻"到底缺了什么"。
    const UserConfig &uc = (*m_config).getUserConfig();
    if (uc.staFromCode.isEmpty()) {
        const QString message = _("请先填写出发站！");
        postLog(message);
        emit validationFailed(_("from"), message);
        return;
    }
    if (uc.staToName.isEmpty()) {
        const QString message = _("请先填写到达站！");
        postLog(message);
        emit validationFailed(_("to"), message);
        return;
    }
    if (m_selection->passengers().isEmpty()) {
        const QString message = _("请先选择乘车人！");
        postLog(message);
        emit validationFailed(_("passenger"), message);
        return;
    }
    if (m_selection->trainList().isEmpty()) {
        const QString message = _("请先选择车次！");
        postLog(message);
        emit validationFailed(_("train"), message);
        return;
    }
    if (m_selection->seatTypes().isEmpty()) {
        const QString message = _("请先选择席别！");
        postLog(message);
        emit validationFailed(_("seat"), message);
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
        return;
    }
    beginGrabWithLoginProbe();
}

void GrabController::setLoginProbeTimeoutMs(int ms)
{
    m_loginProbeTimer->setInterval(ms > 0 ? ms : 10000);
}

void GrabController::beginGrabWithLoginProbe()
{
    // Idle（手动确认后）与 Pending（定时到点）都从这里进入；其它状态说明
    // 已经在抓票/正在探测，重入只会重复发探测请求。
    if (m_state != GrabState::Idle && m_state != GrabState::Pending) {
        return;
    }
    m_state = GrabState::WaitingLogin;
    postLog(_("正在检查登录状态…"));
    // A3：起一个 10s 看门狗。状态机拒绝入口、请求丢失或回包不到达时，
    // 都能靠它脱离 WaitingLogin，不再出现"正在检查登录状态"永久卡住。
    m_loginProbeTimer->start();
    m_executor->post([login = m_login]() { login->getLoginConf(); });
}

void GrabController::onLoginConfProbed(bool isLogin)
{
    // 程序启动时的那次探测也走同一个信号：不在 WaitingLogin 就不属于本轮。
    // 超时后状态已回 Idle，迟到的回包同样在这里被丢弃。
    if (m_state != GrabState::WaitingLogin) {
        return;
    }
    m_loginProbeTimer->stop();
    if (!isLogin) {
        postLog(_("登录态已失效，抢票未启动；请先登录后再试。"));
        emit loginRequired();
        stop(); // WaitingLogin → Idle，显式终态：不会自己开始轮询
        return;
    }
    enterGrabMode();
}

void GrabController::onLoginProbeFailed(const core::FeedbackMessage &message)
{
    // F29：网络/空数据只是没拿到结论，不能说"未登录"；但等待方必须脱离
    // WaitingLogin，否则 10s 超时之前界面一直停在"正在检查登录状态"。
    if (m_state != GrabState::WaitingLogin) {
        return;
    }
    m_loginProbeTimer->stop();
    postLog(message.text);
    emit loginRequired();
    stop();
}

void GrabController::onLoginProbeRejected()
{
    // A3：登录状态机正忙（如扫码轮询中）拒绝了探测入口，请求根本没发出。
    // 立即脱离 WaitingLogin，不等待一个永远不会到达的回包。
    if (m_state != GrabState::WaitingLogin) {
        return;
    }
    m_loginProbeTimer->stop();
    postLog(_("登录流程正在进行中，暂无法确认登录态；抢票未启动，请稍后重试。"));
    emit loginRequired();
    stop();
}

void GrabController::onLoginProbeTimeout()
{
    // A3：10s 内没有任何探测回包（被拒绝未通知 / 请求丢失 / 网络卡住）。
    if (m_state != GrabState::WaitingLogin) {
        return;
    }
    postLog(_("检查登录状态超时，抢票未启动；请确认登录状态后重试。"));
    emit loginRequired();
    stop();
}

bool GrabController::scheduleFixedTime()
{
    if (!(*m_config).grabSetting.fixedTimeGrab) {
        return false;
    }
    QDateTime now = QDateTime::currentDateTime();
    QDateTime end(now);
    QStringList dateList = (*m_config).grabSetting.grabTicketDate.split('-');
    if (dateList.size() > 1) {
        const int month = dateList[0].toInt();
        const int day = dateList[1].toInt();
        int year = now.date().year();
        QDate target(year, month, day);
        // F11：12 月配置 1 月日期时，QDate 落在已过去的当年 -> secs<=0 立即开抢。
        // 推断为次年同月日（若 2/29 在次年无效，midnight 回退由 QDate 处理）。
        if (target.isValid() && target < now.date()) {
            target = QDate(year + 1, month, day);
        }
        end.setDate(target.isValid() ? target : now.date());
    }
    end.setTime(QTime((*m_config).grabSetting.grabTicketHour,
                      (*m_config).grabSetting.grabTicketMinute,
                      (*m_config).grabSetting.grabTicketSecond));
    const qint64 secs = now.secsTo(end);
    if (secs <= 0) {
        return false;
    }
    // F11：secs*1000 可能超出 int（跨年可到一年），clamp 到 QTimer 可接受上限，
    // 避免 int 溢出成负数导致定时器立即触发。
    const qint64 millis = qMin(secs * 1000, qint64(INT_MAX));
    m_fixedTimer->start(static_cast<int>(millis));
    // 按时刻触发是 fixedTimeGrab 这一件事，不碰 grab_mode：
    // 用户选的轮询节奏与本次排队时间互不覆盖。
    postLog(_("定时抢票已排队，触发时间%1；刷票模式保持不变")
                        .arg(end.toString(_("yyyy-MM-dd hh:mm:ss"))));
    return true;
}

void GrabController::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

void GrabController::rejectPendingConfirmation()
{
    // P1-4：确认条被覆盖/隐藏时结算挂起状态。回调已在 emit 侧持有 guard，
    // 这里只把控制器状态复位，使下一次 start() 能重新走确认流程。
    if (m_confirmation == ConfirmationState::Pending) {
        m_confirmation = ConfirmationState::Rejected;
    }
}

void GrabController::stop()
{
    // P1-4：任何停止路径都要结算挂起的确认标志，避免本次运行抢票入口失效。
    rejectPendingConfirmation();
    // 幂等：空闲时什么都不做。
    if (m_state == GrabState::Idle) {
        return;
    }
    // A3：离开任何非 Idle 状态都停掉登录探测看门狗，避免残留定时器。
    if (m_loginProbeTimer->isActive()) {
        m_loginProbeTimer->stop();
    }
    if (m_state == GrabState::Pending) {
        // 还没进入抓票：只需要撤掉定时器，不必去停网络流程。
        m_state = GrabState::Idle;
        if (m_fixedTimer->isActive()) {
            m_fixedTimer->stop();
        }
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

    publishSelectionSnapshot();

    m_queryTimer->setInterval(1000);
    m_queryTimer->start();
    m_progressTimer->start(100);
    m_interval = 1000;

    if (m_showPriceProvider && m_showPriceProvider()) {
        emit switchPriceDisplayRequested();
    }

    scheduleMaintenanceGuard();
    emit grabStateChanged(true);
}

void GrabController::exitGrabMode()
{
    // P1-1：停止抢票必须先让在途查询轮次失效（推进代次 + cancel），
    // 否则第 N 轮回包 generation 仍相等，presenter 会按已冻结的 wantTicket
    // 重新投递 submitFromQuery/candidateEntry —— 用户点了停止仍会下单。
    // 这一步是同步的（advance+cancel 都在 GUI 线程完成），早于任何迟到回包。
    if (m_roundStopper) {
        m_roundStopper();
    }
    m_executor->post([orderFlow = m_orderFlow]() { orderFlow->stopTicketFlows(); });

    m_queryTimer->stop();
    m_progressTimer->stop();
    m_interval = 0;
    m_fastIntervalRounds = 0;
    m_fastIntervalFallbackNotified = false;
    if (m_skipMaintenanceTimer->isActive()) {
        m_skipMaintenanceTimer->stop();
    }

    emit grabStateChanged(false);
}

void GrabController::scheduleMaintenanceGuard()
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
    if (interval > 0) {
        m_skipMaintenanceTimer->setInterval(int(interval * 1000));
        m_skipMaintenanceTimer->start();
    }
}

void GrabController::doGrabTicket()
{
    if (m_state != GrabState::Grabbing) {
        return;
    }

    // 节奏只从配置模型读取；旧实现读单选按钮还会反过来 setQueryTicketMode()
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

    m_queryTimer->setInterval(m_interval);
    m_progressTimer->setInterval(m_interval >> 3);
    emit progressMaximumChanged(m_interval);
    emit progressResetRequested();
    emit queryDue();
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
        prompt += _("<b>%1 %2:%3:%4</b><br><br>").arg((*m_config).grabSetting.grabTicketDate)
                      .arg((*m_config).grabSetting.grabTicketHour, 2, 10, QLatin1Char('0'))
                      .arg((*m_config).grabSetting.grabTicketMinute, 2, 10, QLatin1Char('0'))
                      .arg((*m_config).grabSetting.grabTicketSecond, 2, 10, QLatin1Char('0'));
    } else {
        prompt += _("未启用<br><br>");
    }

    prompt += _("日期：%1<br>").arg((*m_config).userConfig.tourDate);
    prompt += _("起始站：%1<br>").arg((*m_config).userConfig.staFromName);
    prompt += _("到达站：%1<br><br>").arg((*m_config).userConfig.staToName);
    prompt += _("乘车人：");
    const QList<QString> &passengers = m_selection->passengers();
    for (const auto &p : passengers) {
        prompt += p + _("、");
    }
    prompt.truncate(prompt.length() - 1);

    prompt += _("<br>席别：");
    const QList<QString> &seatType = m_selection->seatTypes();
    for (const auto &s : seatType) {
        prompt += s + _("、");
    }
    prompt.truncate(prompt.length() - 1);

    prompt += _("<br>车次：");
    const QList<core::TrainIdentifyKey> &train = m_selection->trainList();
    int count = static_cast<int>(qMin(train.size(), 50));
    for (int i = 0; i < count; i++) {
        // 车次身份是结构化的，可读文本由 core 生成：这里不再自己拼串。
        QString s = core::trainKeyText(train[i]);
        prompt += s.remove('(') + _("、");
    }
    if (count < train.size()) {
        prompt += _("...(更多已隐藏)");
    }
    prompt.truncate(prompt.length() - 1);
    prompt += _("<br>");
    return prompt;
}

} // namespace app
