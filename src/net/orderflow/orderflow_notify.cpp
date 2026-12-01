#include "net/orderflow/orderflowimpl.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "net/queryprotocolstate.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "12306.h"
#include "core/analysis/analysis.h"
#include "core/protocol/traininfoparser.h"

#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <climits>

using namespace core::orderflow;

void OrderFlowImpl::mayFrozenCurrentTrain(const QString &dispMsg)
{
    SessionData *sd = &this->sessionData;

    if (config()->grabSetting.autoFrozenTrain) {
        logMessage(dispMsg);
        m_state.frozenTrain.addFrozenTrain(core::trainLabel(sd->submitTicketInfo.trainCode, sd->submitTicketInfo.fromStationName, sd->submitTicketInfo.toStationName),
                                   config()->grabSetting.frozenSeconds);
    }
}

void OrderFlowImpl::showCandidateWarn(const QString &face_check_code, bool is_show_qrcode)
{
    if (face_check_code == _("01") ||
        face_check_code == _("11")) {
        logMessage(_("证件信息正在审核中，请您耐心等待，审核通过后可继续完成候补操作"));
    } else if (face_check_code == _("03") ||
               face_check_code == _("13")) {
        logMessage(_("证件信息审核失败，请检查所填写的身份信息内容与原证件是否一致"));
    } else if (face_check_code == _("04") ||
               face_check_code == _("14")) {

        if (!is_show_qrcode) {
            logMessage(_("通过人证一致性核验的用户及激活的“铁路畅行”会员可以提交候补需求，"
                              "请您按照操作说明在铁路12306app上完成人证核验"));
        }
    } else if (face_check_code == _("02") ||
               face_check_code == _("12")) {
        logMessage(_("系统忙，请稍后再试！"));
    }
}

void OrderFlowImpl::sendMail()
{
    SessionData *sd = &this->sessionData;
    if (config()->notifySetting.emailNotify.notifyEmailEnable) {
        QString mailTemplate = "<html>"
                               "<head>"
                               "<meta charset=\"UTF-8\">"
                               "</head>"
                               "<body>"
                               "<p>恭喜您预订的车次%1已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：</p>"
                               "<br />"
                               "<table border=\"1\" style=\"color: #8B1A1A; background-color: #FFFAFA; margin-left: 20px\">"
                               "<tr>"
                               "<td>乘客</td><td>下单时间</td><td>乘车日期</td><td>车次</td><td>席别</td><td>始发站</td><td>终点站</td>"
                               "<td>出发站</td><td>到达站</td><td>出发时间</td><td>到达时间</td><td>历时</td>"
                               "</tr>";
        QString mailContent;
        QDateTime now = QDateTime::currentDateTime();
        mailContent += mailTemplate.arg(sd->submitTicketInfo.trainCode);
        for (int i = 0; i < sd->submitTicketInfo.submitSeatType.size(); i++) {
            mailContent += _("<tr>");
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.submitSeatType[i].first);
            mailContent += _("<td>%1</td>").arg(now.toString(_("yyyy-MM-dd hh:mm:ss")));
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.date);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.trainCode);
            mailContent += _("<td>%1</td>").arg(seatTypeCodeToName(sd->submitTicketInfo.submitSeatType[i].second));
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.startSTationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.endStationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.fromStationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.toStationName);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.fromTime);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.toTime);
            mailContent += _("<td>%1</td>").arg(sd->submitTicketInfo.travelTime);
            mailContent += _("</tr>");
        }
        mailContent += "</table>"
            "<p>您收到此通知是因为您在<a href=\"https://www.op9.top\">云映程序</a>配置了此邮箱，"
            "如您未使用<a href=\"https://www.op9.top\">云映程序</a>进行过相关配置或未授权他人使用此邮箱，请忽略本邮件。</p>"
            "</body>"
            "</html>";
        events().mailRequested(mailContent);
    }
}

void OrderFlowImpl::sendCandidateMail()
{
    SessionData *sd = &this->sessionData;
    if (config()->notifySetting.emailNotify.notifyEmailEnable) {
        QString mailTemplate = "<html>"
                               "<head>"
                               "<meta charset=\"UTF-8\">"
                               "</head>"
                               "<body>"
                               "<p>恭喜您候补车票已经出票成功，请您及时支付，否则订单超时将自动取消，订单详情如下：</p>"
                               "<br />"
                               "<table border=\"1\" style=\"color: #8B1A1A; background-color: #FFFAFA; margin-left: 20px\">"
                               "<tr>"
                               "<td>乘客</td><td>下单时间</td><td>乘车日期</td><td>车次</td><td>席别</td>"
                               "</tr>";
        QString mailContent;
        QDateTime now = QDateTime::currentDateTime();
        mailContent += mailTemplate;
        QString text;
        for (int i = 0; i < sd->candidateInfo.passengers.size(); i++) {
            mailContent += _("<tr>");
            mailContent += _("<td>%1</td>").arg(sd->candidateInfo.passengers[i]);
            mailContent += _("<td>%1</td>").arg(now.toString(_("yyyy-MM-dd hh:mm:ss")));
            mailContent += _("<td>");

            for (auto &trainDate : sd->candidateInfo.diffDateTrain) {
                text += trainDate.date + ("、");
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("</td>");
            text.clear();
            for (auto &trainAtDate : sd->candidateInfo.diffDateTrain) {
                for (auto &train : trainAtDate.train) {
                    if (!text.contains(train.trainCode))
                        text += train.trainCode + _("、");
                }
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("<td>%1</td>").arg(text);
            text.clear();
            for (auto &seatType : sd->candidateInfo.allSeatType) {
                text += seatTypeCodeToName(seatType) + _("、");
            }
            if (!text.isEmpty()) {
                text.truncate(text.length() - 1);
            }
            mailContent += _("<td>%1</td>").arg(text);
            mailContent += _("</tr>");
            text.clear();
        }
        mailContent += "</table>"
                       "<p>您收到此通知是因为您在<a href=\"https://www.op9.top\">云映程序</a>配置了此邮箱，"
                       "如您未使用<a href=\"https://www.op9.top\">云映程序</a>进行过相关配置或未授权他人使用此邮箱，请忽略本邮件。</p>"
                       "</body>"
                       "</html>";
        events().mailRequested(mailContent);
    }
}
