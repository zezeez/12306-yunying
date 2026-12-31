#include "app/presentation/analysismessages.h"

#include "core/domain/literals.h"
#include "core/domain/order_limits.h"
#include "core/domain/seat_type_catalog.h"
#include "core/domain/ticket_count.h"
#include <QtGlobal>

namespace app {

namespace {

using core::analysis::AnalysisEvent;
using core::analysis::SeatRule;
using core::analysis::TrainRule;

QString trainRuleText(TrainRule rule)
{
    switch (rule) {
    case TrainRule::SufficientTicket:
        return _("余票充足的车次优先提交");
    case TrainRule::SelectedOrder:
        return _("按选中车次的顺序提交");
    case TrainRule::ShortestTravel:
        return _("行程时间短的车次优先提交");
    case TrainRule::EarliestDeparture:
        return _("按列车发车时间顺序提交");
    }
    return QString();
}

QString seatRuleText(SeatRule rule)
{
    switch (rule) {
    case SeatRule::SufficientFirst:
        return _("余票充足的席别优先提交");
    case SeatRule::SelectedOrder:
        return _("按选中席别的顺序提交");
    case SeatRule::CheapestWhenSufficient:
        return _("余票充足时价格低的席别优先提交");
    case SeatRule::CheapestFirst:
        return _("价格低的席别优先提交");
    case SeatRule::MostExpensiveFirst:
        return _("价格高的席别优先提交");
    }
    return QString();
}

QString ticketText(int ticketCount)
{
    return core::TicketCount(ticketCount).isPlenty() ? _("充足") : _("%1张").arg(ticketCount);
}

// 学生票可提交席别名（硬座/硬卧/无座/一等座/二等座/动卧），名单只从席别表取，
// 不在提示文案里另抄一份。
QString studentSeatText()
{
    return core::SeatTypeCatalog::studentTicketSelectableSeatNames().join(QStringLiteral("、"));
}

}  // namespace

QStringList analysisMessages(const core::analysis::AnalysisResult &result)
{
    QStringList messages;
    // 失败是唯一结论：不让 "picks 非空但提交串为空" 只留几条跳过提示而静默过关。
    if (!result.ok()) {
        switch (result.failure) {
        case core::analysis::FailureReason::PassengerIdentityMismatch:
            messages.append(_("本轮选车失败：乘车人身份无法唯一匹配，未生成提交串，请重新选择乘车人"));
            break;
        case core::analysis::FailureReason::UnsupportedSeatType:
            messages.append(_("本轮选车失败：所选席别没有对应的提交码，未生成提交串"));
            break;
        case core::analysis::FailureReason::StudentSeatNotAllowed:
            messages.append(_("本轮选车失败：学生票仅支持 %1 席别，所选席别不支持，请调整席别")
                                .arg(studentSeatText()));
            break;
        case core::analysis::FailureReason::TooManyPassengers:
            messages.append(_("本轮选车失败：单笔订单最多提交 %1 位乘车人，请分批下单")
                                .arg(core::kMaxPassengersPerOrder));
            break;
        case core::analysis::FailureReason::NoSeatBookable:
            messages.append(_("本轮选车失败：所选车次没有可提交的席别"));
            break;
        case core::analysis::FailureReason::NoTrainMatched:
        case core::analysis::FailureReason::TrainNotFound:
        case core::analysis::FailureReason::NotEnoughTicket:
            messages.append(_("本轮选车失败：没有满足条件的车次或余票不足"));
            break;
        case core::analysis::FailureReason::None:
            break;
        }
    }
    for (const AnalysisEvent &event : result.events) {
        switch (event.kind) {
        case AnalysisEvent::Kind::TrainRuleApplied:
            messages.append(_("检测到可预订的已选中车次，使用规则：%1")
                                .arg(trainRuleText(event.trainRule)));
            break;
        case AnalysisEvent::Kind::TrainSelected: {
            const core::analysis::SelectedTrain &train = result.train;
            messages.append(
                _("已选中车次%1 始发站：%2, 终点站：%3, 出发站：%4, 到达站：%5, 出发时间：%6, 到达时间：%7, 历时：%8")
                    .arg(train.row[ESTATIONTRAINCODE], train.startStation, train.endStation,
                         train.fromStation, train.toStation, train.row[ESTARTTIME],
                         train.row[EARRIVETIME], train.row[ESPENDTIME]));
            break;
        }
        case AnalysisEvent::Kind::SeatRuleApplied:
            messages.append(_("正在选择席别，使用规则：%1").arg(seatRuleText(event.seatRule)));
            break;
        case AnalysisEvent::Kind::SeatPicked:
            messages.append(_("已选择席别%1, 余票%2")
                                .arg(event.seatName, ticketText(event.ticketCount)));
            break;
        case AnalysisEvent::Kind::SeatTakesInsufficient:
            messages.append(
                _("当前车次已选席别余票不足，已开启余票不足自动提交，继续提交..."));
            break;
        case AnalysisEvent::Kind::SeatTypeUnsupported:
            messages.append(_("不支持的席别类型：") + event.seatName);
            break;
        case AnalysisEvent::Kind::SeatTypeNotAllowed:
            messages.append(_("学生票仅支持 %1 席别，已跳过不支持的席别：%2")
                                .arg(studentSeatText(), event.seatName));
            break;
        case AnalysisEvent::Kind::SubmitInfoGenerated:
            messages.append(_("正在生成提交信息..."));
            break;
        case AnalysisEvent::Kind::CandidateSeatSkipped:
            messages.append(_("当前%1车次%2席别提交的候补订单较多，跳过...")
                                .arg(event.trainCode, event.seatName));
            break;
        case AnalysisEvent::Kind::PassengerIdentityAmbiguous:
            // P1-6：乘客身份无法唯一匹配，整条已跳过；明确提示而非静默漏人。
            messages.append(_("乘车人身份无法唯一识别，已跳过：%1").arg(event.detail));
            break;
        case AnalysisEvent::Kind::PassengerTypeNotAllowed:
            // initDc 在 0X00 查询下只给学生票票种；非学生身份不得混入提交串。
            messages.append(_("学生票模式只能提交学生身份乘车人，不能提交成人；成人将不会提交，已跳过：%1")
                                .arg(event.detail));
            break;
        case AnalysisEvent::Kind::PassengerLimitExceeded:
            messages.append(_("单笔订单最多提交 %1 位乘车人，当前已选 %2 位，超出上限，请分批下单")
                                .arg(core::kMaxPassengersPerOrder).arg(event.detail));
            break;
        }
    }
    return messages;
}

QStringList candidateMessages(const core::analysis::CandidateResult &result)
{
    QStringList messages;
    // T11：按轮聚合并去重（车次×席别）。原实现逐条 postLog，10 趟×2–3 席
    // 会每轮刷 20–30 行完全相同的内容，既淹没下单/提交日志又快速填满
    // 5000 行日志窗口，放大高亮与过滤重放成本。
    QStringList skippedPairs;
    for (const AnalysisEvent &event : result.events) {
        if (event.kind != AnalysisEvent::Kind::CandidateSeatSkipped) {
            continue;
        }
        const QString pair = _("%1 %2").arg(event.trainCode, event.seatName);
        if (!skippedPairs.contains(pair)) {
            skippedPairs.append(pair);
        }
    }
    if (!skippedPairs.isEmpty()) {
        messages.append(_("当前有 %1 个车次席别提交的候补订单较多，已跳过：%2")
                            .arg(skippedPairs.size()).arg(skippedPairs.join(QStringLiteral("、"))));
    }
    return messages;
}

QString midStationMessage(const net::MidStationNotice &notice)
{
    // 日志/提示文本里的富文本强调色；用命名色 red（等价 #FF0000）避免在
    // 非 GUI 目标里（tst_net 不链接 QtGui）引入 QColor 依赖。
    const QString alertColor = QStringLiteral("red");
    const QString open = QStringLiteral("<font color=\"%1\">").arg(alertColor);
    const QString close = QStringLiteral("</font>");
    QString message = _("列车 %1%2 %3-%4%5 尚有")
                          .arg(open, notice.trainCode, notice.fromStation, notice.toStation,
                               close);
    for (const QPair<QString, int> &seat : notice.seats) {
        message.append(_("%1余票%2%3%4，")
                           .arg(seat.first, open, ticketText(seat.second), close));
    }
    // C4：负数表示"比到达站多买的站数"，文案必须取绝对值，不能显示"多买 -N 站"。
    if (notice.extraStations < 0) {
        message.append(_("比到达站 %1 %2多买 %3 站%4，")
                           .arg(notice.midStation, open)
                           .arg(qAbs(notice.extraStations))
                           .arg(close));
    } else {
        message.append(_("比到达站 %1 需%2补票 %3 站%4，")
                           .arg(notice.midStation, open)
                           .arg(notice.extraStations)
                           .arg(close));
    }
    message.append(_("余票信息实时变化，请以查询为准"));
    return message;
}

QString paymentFailureUserText(const QString &categoryName)
{
    if (categoryName == QLatin1String("transient")) {
        return _("网络繁忙或连接超时，请稍后重试");
    }
    if (categoryName == QLatin1String("session-expired")) {
        return _("登录状态已失效，请重新登录后再试");
    }
    if (categoryName == QLatin1String("business-rejected")) {
        return _("支付请求被业务规则拒绝，请前往 12306 网站或手机 APP 核对订单");
    }
    if (categoryName == QLatin1String("protocol")) {
        return _("支付响应数据异常，请前往 12306 网站或手机 APP 核对订单状态");
    }
    if (categoryName == QLatin1String("fatal")) {
        return _("支付请求未能完成，请稍后重试或前往 12306 网站支付");
    }
    return _("支付未完成，请稍后重试或前往 12306 网站核对订单");
}

}  // namespace app
