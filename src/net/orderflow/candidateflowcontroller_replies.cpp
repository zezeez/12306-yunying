#include "net/orderflow/candidateflowcontroller.h"

#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/orderflow/candidate_reply.h"
#include "core/protocol/train_row_fields.h"
#include "core/protocol/traininfoparser.h"
#include "core/selection/analysis.h"
#include "core/selection/analysis_batch.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/contracts/iloginservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/transport/httptransport.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <climits>
#include "core/domain/seat_type_catalog.h"

using namespace core::orderflow;

void CandidateFlowController::queryDiffDateTicketReply(QNetworkReply *reply, const QString &date)
{
    applyEvent(processDiffDateTicketReply(reply, date));
}

CandidateEvent CandidateFlowController::processDiffDateTicketReply(QNetworkReply *reply,
                                                                  const QString &reqDate)
{
    // T6：预取回包可能早于 WaitingDiffDate 到达，故允许在 Begin 主链路各态
    // 直接缓存；其它阶段（终态等）的迟到回包仍丢弃。
    const auto nowState = state();
    const bool waiting = nowState == CandidateFlowWaitingDiffDate;
    const bool prefetchWindow = nowState == CandidateFlowCheckingFace
        || nowState == CandidateFlowSubmitting
        || nowState == CandidateFlowInitializingPassengers
        || nowState == CandidateFlowCheckingQueue;
    if (!waiting && !prefetchWindow) {
        return core::orderflow::CandidateEvent::None;
    }
    if (m_round) {
        m_round->prefetchInFlight.removeAll(reqDate);
    }

    // #33：与余票主查询一致，走 replyIsOkDocument + QJsonArray 直读，
    // 不让 data.result/data.map 走 toVariant() 全树转换。
    QVariantMap varMap;
    QJsonDocument doc;
    const core::ReplyResult replyCheck = http().replyIsOkDocument(reply, doc, varMap);
    if (!replyCheck.isOk()) {
        if (!waiting) {
            // 预取失败不缓存：进入 WaitingDiffDate 时会重发并走既有重试路径。
            return core::orderflow::CandidateEvent::None;
        }
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryDiffDate, _("候补跨日期查询"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    const QJsonObject top = doc.object();
    const QJsonObject data = top.value(QStringLiteral("data")).toObject();
    const bool status = top.value(QStringLiteral("status")).toBool();
    // 请求时带了哪个日期，这里就用哪个日期，不再从 URL 反推
    const QString date = reqDate;

    QStringList rawLines;
    const QJsonArray resultArray = data.value(_("result")).toArray();
    rawLines.reserve(resultArray.size());
    for (const QJsonValue &value : resultArray) {
        rawLines.append(value.toString());
    }
    core::StationCodeMap stationMap;
    const QJsonObject stationObj = data.value(_("map")).toObject();
    for (auto it = stationObj.constBegin(); it != stationObj.constEnd(); ++it) {
        stationMap.insert(it.key(), it.value().toString());
    }

    // 空结果（该日期没有候补车次）是正常业务状态：记为「本日期已更新、无新增」，
    // 继续走下面的收尾逻辑，而不是把整轮候补判成失败。
    const core::orderflow::DiffDateVerdict verdict =
        core::orderflow::judgeDiffDateReply(status, !rawLines.isEmpty(), !stationMap.isEmpty());
    if (verdict == core::orderflow::DiffDateVerdict::ServerFailed
        || verdict == core::orderflow::DiffDateVerdict::Malformed) {
        if (!waiting) {
            // 预取阶段不污染本轮失败事实：WaitingDiffDate 会重发并走既有重试路径。
            logMessage(_("候补跨日期预取失败，稍后重试"));
            return core::orderflow::CandidateEvent::None;
        }
        // C1：额外日期的瞬时失败按 kRetryDiffDate 预算退避重试，
        // 不再直接判 Failed 并误报"有副作用，请核对订单状态"。
        const core::ReplyResult businessCheck = businessReply(
            replyCheck,
            verdict == core::orderflow::DiffDateVerdict::Malformed
                ? core::FailureCategory::Protocol : core::FailureCategory::Transient,
            verdict == core::orderflow::DiffDateVerdict::Malformed
                ? _("候补查询结果缺少车站映射") : _("候补跨日期查询失败"));
        const auto decision = handleCandidateCheck(businessCheck, flowkeys::kRetryDiffDate,
                                                   _("候补跨日期查询"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    struct CandidateDateInfo dInfo;
    dInfo.date = date;
    dInfo.hasUpdate = true;
    QStringList messages;
    if (verdict == core::orderflow::DiffDateVerdict::NoTrains) {
        logMessage(_("候补日期 %1 没有可候补车次").arg(date));
        // 空结果只表示「这一轮没查到车」，不要把上一轮该日期已经收集到的车次清掉。
        const auto &existingDates = m_context.candidateInfo.diffDateTrain;
        for (const auto &existing : existingDates) {
            if (existing.date == date) {
                dInfo.train = existing.train;
                break;
            }
        }
    } else if (config()->candidateSetting.isCandidate) {
        // 候补行后续要读 ECANDIDATRAINFLAG(37) / ECANDIDATESEATLIMIT(38)，
        // 行长度下限必须由消费者需求（kTrainRowSeatFields = 39）推导。
        TrainInfoParseOptions parseOptions;
        parseOptions.requiredFields = core::kTrainRowSeatFields;
        parseOptions.minimumFields = core::kTrainRowSeatFields;
        parseOptions.requireSecret = true;
        parseOptions.requireTrainCode = true;
        const auto &parsedTrains = TrainInfoParser::parseStringList(rawLines, parseOptions);
        QVector<QStringList> allTrain;
        for (const QStringList &trainInfo : parsedTrains) {
            allTrain.push_back(trainInfo);
        }
        if (!allTrain.isEmpty()) {
            core::SelectionContext selection;
            // 读冻结的那份选择：流程开始之后界面再改也不影响本轮候补。
            selection.seatTypes = m_context.selection.candidateSeatTypes;
            selection.passengers = QStringList(m_context.candidateInfo.passengers.cbegin(),
                                                m_context.candidateInfo.passengers.cend());
            const net::ProtocolClient::ConfigSnapshot cfg = config();
            selection.grabSetting = cfg->grabSetting;
            selection.candidateSetting = cfg->candidateSetting;
            // 快照只带值：候补分析不挑车次，冻结表对它没有影响；发现的席别
            // 在分析返回后统一写回，不再由 core 回调本对象。
            // 分析层只产出事实；措辞由 app 层拼（m_messages.candidateMessages）。
            core::analysis::SelectionSnapshot snapshot;
            snapshot.trains = core::trainRowsFromLists(allTrain);
            snapshot.context = selection;
            snapshot.stationMap = stationMap;
            // 与界面侧共用同一条批量分析入口；这里本来就在网络线程，命令同步执行。
            core::analysis::AnalysisRequest request;
            request.wantCandidate = true;
            request.date = date;
            request.seatTypes = m_context.selection.candidateSeatTypes;
            request.trains = m_context.selection.candidateTrains;
            request.candidateSnapshot = snapshot;
            const core::analysis::CandidateResult candidateResult =
                core::analysis::analyzeBatch(request).candidate;
            // 分析结束后统一提交：同一"发现的席别"事实只有这一条回写路径。
            for (QChar code : candidateResult.discoveredSeatTypes) {
                if (!m_context.candidateInfo.allSeatType.contains(code)) {
                    m_context.candidateInfo.allSeatType.append(code);
                }
            }
            if (m_messages.candidateMessages) {
                messages = m_messages.candidateMessages(candidateResult);
            }
            if (candidateResult.hasCandidate) {
                dInfo = candidateResult.candidateInfo;
            }
        } else {
            logMessage(_("候补日期 %1 没有可候补车次").arg(date));
        }
    } else {
        logMessage(_("候补日期 %1 没有可候补车次").arg(date));
    }
    if (date.isEmpty() || !m_round) {
        if (!waiting) {
            return core::orderflow::CandidateEvent::None;
        }
        recordFailure(m_context, core::FailureCategory::Protocol, _("候补日期信息缺失"));
        return core::orderflow::CandidateEvent::Failed;
    }
    // 缓存结果：预取早于 diffDateTrain 建好时也能安全落盘，等
    // getCandidateQueueNumReply / WaitingDiffDate 再按日期应用。
    core::orderflow::DiffDatePrefetchResult &cached = m_round->diffDatePrefetch[date];
    cached.date = date;
    cached.info = dInfo;
    cached.messages = messages;
    cached.ready = true;
    cached.messagesEmitted = false;
    if (!waiting) {
        return core::orderflow::CandidateEvent::None;
    }
    bool foundDate = false;
    for (const auto &candidateDate : m_context.candidateInfo.diffDateTrain) {
        if (candidateDate.date == date) {
            foundDate = true;
            break;
        }
    }
    if (!foundDate) {
        logMessage(_("候补日期信息不存在"));
        recordFailure(m_context, core::FailureCategory::Protocol, _("候补日期信息不存在"));
        return core::orderflow::CandidateEvent::Failed;
    }
    const bool allDatesUpdated = applyDiffDatePrefetchToContext();
    return allDatesUpdated ? core::orderflow::CandidateEvent::Succeeded
                           : core::orderflow::CandidateEvent::None;
}

void CandidateFlowController::checkFaceReply(QNetworkReply *reply)
{
    applyEvent(processCheckFaceReply(reply));
}

CandidateEvent CandidateFlowController::processCheckFaceReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(CandidateFlowCheckingFace, "checkFace")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        QString m = messages.isEmpty() ? _("status is false") : messages[0];
        logMessage(_("候补下单时遇到错误: ") + m);
        if (m.startsWith(_("目前您已有待支付的候补订单"))) {
            if (config()->candidateSetting.onlyCandidate) {
                return core::orderflow::CandidateEvent::ExistingOrder;
            }
            // 混合模式下告诉界面：本轮候补已有待支付单、不再继续候补。
            // R2-L2：额外发 candidateBlocked() 作为会话级稳定事实，让 app 层
            // 在本次会话余下的查询里不再重复投递 candidateEntry（避免每轮
            // 重复 checkFace/flowTerminated）。只发结束事实，不清「候补购票」
            // 配置——那是用户的持久选择。
            emit candidateFinished(false, false);
            emit candidateBlocked();
            const auto decision = handleCandidateCheck(businessReply(replyCheck,
                core::FailureCategory::BusinessRejected, _("已有待支付候补订单")),
                flowkeys::kRetryCheckFace, _("候补人证核验"));
            return decision.value_or(core::orderflow::CandidateEvent::Failed);
        }
        const auto decision = handleCandidateCheck(classifyBusinessReply(replyCheck, m),
            flowkeys::kRetryCheckFace, _("候补人证核验"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool login_flag = data[_("login_flag")].toBool();
    if (login_flag) {
        bool face_flag = data[_("face_flag")].toBool();
        QString face_check_code = data[_("face_check_code")].toString();
        if (face_flag == false) {
            bool is_show_qrcode = data[_("is_show_qrcode")].toBool();
            showCandidateWarn(face_check_code, is_show_qrcode);
            logMessage(_("候补下单时遇到错误: 人证核验未通过"));
            const auto decision = handleCandidateCheck(businessReply(replyCheck,
                core::FailureCategory::BusinessRejected, _("人证核验未通过")),
                flowkeys::kRetryCheckFace, _("候补人证核验"));
            return decision.value_or(core::orderflow::CandidateEvent::Failed);
        } else {
            return core::orderflow::CandidateEvent::Succeeded;
        }
    } else {
        logMessage(_("候补下单时遇到错误: 用户未登陆"));
        emit candidateFinished(false, config()->candidateSetting.onlyCandidate);
        // R2-P2-10：reportSessionLost() 经 loginStateLost 同步重入本流程的
        // failIfActive()→终态钩子，m_context 已被清空。此后不能再写 m_context
        // 或再派发事件（失败原因已由 failIfActive 记录）。返回 None 避免把失败
        // 原因写进已清空上下文、也避免对终态流程二次 dispatch。
        m_login.reportSessionLost();
        return core::orderflow::CandidateEvent::None;
    }
    return core::orderflow::CandidateEvent::None;
}
void CandidateFlowController::submitCandidateOrderRequestReply(QNetworkReply *reply)
{
    applyEvent(processSubmitCandidateOrderRequestReply(reply));
}

CandidateEvent CandidateFlowController::processSubmitCandidateOrderRequestReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(CandidateFlowSubmitting, "submitCandidate")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("提交候补需求"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    bool flag = data[QStringLiteral("flag")].toBool();
    if (flag) {
        return core::orderflow::CandidateEvent::Succeeded;
    } else {
        QString face_check_code = data[QStringLiteral("face_check_code")].toString();
        bool is_show_qrcode = data[QStringLiteral("is_show_qrcode")].toBool();
        showCandidateWarn(face_check_code, is_show_qrcode);
        const auto decision = handleCandidateCheck(classifyBusinessReply(replyCheck, face_check_code),
            flowkeys::kRetryCandidateQueue, _("提交候补需求"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
}

void CandidateFlowController::passengerInitApiReply(QNetworkReply *reply)
{
    applyEvent(processPassengerInitApiReply(reply));
}

CandidateEvent CandidateFlowController::processPassengerInitApiReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(CandidateFlowInitializingPassengers, "initPassengers")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateInitPassengers, _("候补乘车人初始化"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    QList<QVariant> jzdhDiffSelect = data[_("jzdhDiffSelect")].toList();
    int endTime;
    if (jzdhDiffSelect.isEmpty()) {
        logMessage(_("服务器没有返回候补截止时间！"));
        const auto decision = handleCandidateCheck(businessReply(replyCheck,
            core::FailureCategory::Transient, _("服务端未返回候补截止时间")),
            flowkeys::kRetryCandidateInitPassengers, _("候补乘车人初始化"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    int endCandidateMinutes = candidateEndMinutes();
    QVector<int> t(jzdhDiffSelect.size(), 0);
    QVector<QString> m;
    QString disp = _("可选的候补截止时间为：");
    QString dispTime;
    QString tmp;
    int i;
    for (i = 0; i < jzdhDiffSelect.size(); i++) {
        endTime = jzdhDiffSelect[i].toInt();
        if (endTime >= 1440) {
            tmp = _("%1天,").arg(endTime / 1440);
            dispTime.append(tmp);
            m.append(tmp);
        } else if (endTime >= 60) {
            tmp = _("%1小时,").arg(endTime / 60);
            dispTime.append(tmp);
            m.append(tmp);
        } else {
            tmp = _("%1分钟,").arg(endTime);
            dispTime.append(tmp);
            m.append(tmp);
        }
        t[i] = qAbs(endTime - endCandidateMinutes);
    }
    if (!dispTime.isEmpty()) {
        dispTime.truncate(dispTime.length() - 1);
        logMessage(disp + dispTime);
    }
    int min = INT_MAX;
    int s = -1;
    for (i = 0; i < t.size(); i++) {
        if (t[i] < min) {
            min = t[i];
            s = i;
        }
    }
    if (s != -1) {
        m[s].truncate(m[s].length() - 1);
        logMessage(_("已选择最接近的可用候补截止时间: %1").arg(m[s]));
        // 修正结果只落在本轮里，用户配置保持原样：原来的写法是网络线程
        // 直接改 config，属于跨线程写。它属于轮次暂存，下一轮不会继承。
        round().endMinutesOverride = jzdhDiffSelect[s].toInt();
        return core::orderflow::CandidateEvent::Succeeded;
    } else {
        logMessage(_("无可选截止时间，候补流程提前结束！"));
        recordFailure(m_context, core::FailureCategory::BusinessRejected,
                      _("无可选截止时间，候补流程提前结束"));
        return core::orderflow::CandidateEvent::Failed;
    }
}

void CandidateFlowController::getCandidateQueueNumReply(QNetworkReply *reply)
{
    applyEvent(processGetCandidateQueueNumReply(reply));
}

CandidateEvent CandidateFlowController::processGetCandidateQueueNumReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(CandidateFlowCheckingQueue, "candidateQueue")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("查询候补排队"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    QVariantList queueNum = data[_("queueNum")].toList();
    if (!queueNum.isEmpty()) {
        QVariantMap d = queueNum[0].toMap();
        QString queue_info = d[_("queue_info")].toString();
        if (!queue_info.isEmpty()) {
            QString seat_type_code = d[_("seat_type_code")].toString();
            QString train_code = d[_("station_train_code")].toString();
            QString train_date = d[_("train_date")].toString();
            // 12306 偶尔不返回席别代码，取首字符会越界，这里退化成空
            const QChar seatCode = seat_type_code.isEmpty() ? QChar() : seat_type_code[0];
            const QString seatName = seatCode.isNull()
                                          ? _("未知席别")
                                          : core::SeatTypeCatalog::nameOfSubmitCode(seatCode.toLatin1());
            logMessage(_("车次：%1, 乘车日期：%2, 席别：%3 %4")
                                .arg(train_code, train_date, seatName, queue_info));
        }
    }
    // 额外的候补日期：与 Begin 预取共用同一份冻结配置快照口径。
    const QStringList extraDates = extraCandidateDates();
    if (extraDates.isEmpty()) {
        return core::orderflow::CandidateEvent::Succeeded;
    }
    core::orderflow::CandidateRoundState &state = round();
    state.pendingCandidateDates = extraDates;
    for (const QString &date : extraDates) {
        struct CandidateDateInfo dInfo;
        dInfo.date = date;
        dInfo.hasUpdate = false;
        m_context.candidateInfo.diffDateTrain.append(dInfo);
    }
    // T6：直接消费 Begin 阶段已并发预取完成的日期；全部齐备时立即 confirmHB，
    // 不再为额外日期多等一整轮 leftTicket RTT。
    if (applyDiffDatePrefetchToContext()) {
        return core::orderflow::CandidateEvent::Succeeded;
    }
    return core::orderflow::CandidateEvent::DiffDateRequired;
}

void CandidateFlowController::confirmHBReply(QNetworkReply *reply)
{
    applyEvent(processConfirmHBReply(reply));
}

CandidateEvent CandidateFlowController::processConfirmHBReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(CandidateFlowConfirming, "confirmCandidate")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("确认候补"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    bool status = varMap[QStringLiteral("status")].toBool();
    if (!status) {
        QStringList messages = varMap[QStringLiteral("messages")].toStringList();
        if (!messages.isEmpty()) {
            logMessage(messages[0]);
        }
        recordFailure(m_context, core::FailureCategory::BusinessRejected,
                      messages.isEmpty() ? _("确认候补失败") : messages[0]);
        return core::orderflow::CandidateEvent::Failed;
    }
    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        logMessage(_("系统忙，请稍后再试！"));
        const auto decision = handleCandidateCheck(businessReply(replyCheck,
            core::FailureCategory::Transient, _("系统忙")),
            flowkeys::kRetryCandidateQueue, _("确认候补"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    QString msg = data[_("msg")].toString();
    if (!msg.isEmpty()) {
        logMessage(msg);
    }
    bool isAsync = data[_("isAsync")].toBool();
    bool flag = data[_("flag")].toBool();
    if (isAsync) {
        if (flag) {
            return core::orderflow::CandidateEvent::Succeeded;
        } else {
            if (!msg.isEmpty()) {
                logMessage(msg);
            }
            recordFailure(m_context, core::FailureCategory::BusinessRejected,
                          msg.isEmpty() ? _("确认候补失败") : msg);
            return core::orderflow::CandidateEvent::Failed;
        }
    } else {
        if (flag) {
            if (!msg.isEmpty()) {
                logMessage(msg);
            } else {
                logMessage(_("系统错误"));
            }
        }
        recordFailure(m_context, core::FailureCategory::BusinessRejected,
                      msg.isEmpty() ? _("确认候补失败") : msg);
        return core::orderflow::CandidateEvent::Failed;
    }
    return core::orderflow::CandidateEvent::None;
}

void CandidateFlowController::candidateQueryQueueReply(QNetworkReply *reply)
{
    applyEvent(processCandidateQueryQueueReply(reply));
}

CandidateEvent CandidateFlowController::processCandidateQueryQueueReply(QNetworkReply *reply)
{
    if (!m_strategy.expect(CandidateFlowWaitingQueue, "candidateWaiting")) {
        return core::orderflow::CandidateEvent::None;
    }
    QVariantMap varMap;
    const core::ReplyResult replyCheck = http().replyIsOk(reply, varMap);
    if (!replyCheck.isOk()) {
        // 退避重试期间先停掉原来的排队轮询，避免两套计时器同时发同一查询。
        if (replyCheck.isRetryable()) {
            m_strategy.stopPollTimer();
        }
        const auto decision = handleCandidateCheck(replyCheck, flowkeys::kRetryCandidateQueue, _("查询候补结果"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }

    QVariantMap data = varMap[QStringLiteral("data")].toMap();
    if (data.isEmpty()) {
        logMessage(_("系统忙，请稍后再试！"));
        const auto decision = handleCandidateCheck(businessReply(replyCheck,
            core::FailureCategory::Transient, _("系统忙")),
            flowkeys::kRetryCandidateQueue, _("查询候补结果"));
        return decision.value_or(core::orderflow::CandidateEvent::Failed);
    }
    int status = data[_("status")].toInt();
    QString msg = data[_("msg")].toString();
    if (!msg.isEmpty()) {
        logMessage(msg);
    }
    bool isAsync = data[_("isAsync")].toBool();
    bool flag = data[_("flag")].toBool();
    core::orderflow::CandidateEvent event = core::orderflow::CandidateEvent::None;
    if (isAsync) {
        if (flag) {
            if (status == 1) {
                // htmlHref.lineUpPayConfirm
                m_strategy.stopPollTimer();
                QString reserve_no = data[_("reserve_no")].toString();
                if (!prepareCandidateSuccess(reserve_no)) {
                    recordFailure(m_context, core::FailureCategory::Protocol,
                                  _("候补结果缺少候补单号"));
                    return core::orderflow::CandidateEvent::Failed;
                }
                event = core::orderflow::CandidateEvent::Completed;
            } else if (status == -1) {
                logMessage(!msg.isEmpty() ? msg : _("排队失败！"));
                const auto decision = handleCandidateCheck(classifyBusinessReply(replyCheck,
                    msg.isEmpty() ? _("排队失败") : msg),
                    flowkeys::kRetryCandidateQueue, _("查询候补结果"));
                return decision.value_or(core::orderflow::CandidateEvent::Failed);
            } else {
                int waitTime = data[_("waitTime")].toInt();
                int mins = waitTime / 60;
                int secs = waitTime % 60;
                logMessage(_("12306系统正在处理中，预计等待时间%1").arg(mins > 0 ?
                                                       _("%1分%2秒").arg(mins).arg(secs) :
                                                       _("%1秒").arg(secs)));
                m_strategy.startPollTimer(mins > 0 ? 10000 : 1000, [this]() {
                    applyEvent(core::orderflow::CandidateEvent::Retry);
                });
            }
        } else {
            logMessage(!msg.isEmpty() ? msg : _("系统错误"));
            recordFailure(m_context, core::FailureCategory::BusinessRejected,
                          msg.isEmpty() ? _("查询候补结果失败") : msg);
            return core::orderflow::CandidateEvent::Failed;
        }
    } else {
        if (flag) {
            // htmlHref.lineUpPayConfirm
            QString reserve_no = data[_("reserve_no")].toString();
            if (!prepareCandidateSuccess(reserve_no)) {
                recordFailure(m_context, core::FailureCategory::Protocol,
                              _("候补结果缺少候补单号"));
                return core::orderflow::CandidateEvent::Failed;
            }
            event = core::orderflow::CandidateEvent::Completed;
        } else {
            logMessage(!msg.isEmpty() ? msg : _("系统错误"));
            recordFailure(m_context, core::FailureCategory::BusinessRejected,
                          msg.isEmpty() ? _("查询候补结果失败") : msg);
            return core::orderflow::CandidateEvent::Failed;
        }
        m_strategy.stopPollTimer();
    }
    return event;
}
