#include "net/orderflow/candidateflowcontroller.h"

#include "core/domain/literals.h"
#include "core/domain/passenger_type.h"
#include "core/domain/train_description.h"
#include "core/protocol/request_params.h"
#include "core/selection/analysis.h"
#include "core/session/sessiondata.h"
#include "net/common/endpoints.h"
#include "net/query/queryprotocolstate.h"
#include "net/transport/httptransport.h"

#include <algorithm>
#include "core/domain/seat_type_catalog.h"

using net::http::HttpRequest;

using namespace core::orderflow;

void CandidateFlowController::queryDiffDateTicket(const QString &date)
{
    QUrl url;
    // 拷贝一份：快照对象在离开作用域后就没人持有了，配置值要随请求一起存活。
    const UserConfig uc = config()->getUserConfig();
    QString args;

    args = _("?leftTicketDTO.train_date=%1"
                "&leftTicketDTO.from_station=%2&leftTicketDTO.to_station=%3&purpose_codes=ADULT")
                .arg(date, uc.staFromCode, uc.staToCode);
    url.setUrl(m_state.leftTicketUrl() + args);

    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    // 候补跨日期查票属候补流程：只受候补代次约束，订单换代次不作废它。
    http().send(HttpRequest::query(url, headers,
                                   net::http::queryCookieScope(uc.anonymousQuery)),
                reply([this, date](QNetworkReply *r) { queryDiffDateTicketReply(r, date); }));
}

bool CandidateFlowController::chechFace()
{
    const CandidateDateInfo dInfo = m_context.value<CandidateDateInfo>(flowkeys::kCandidateDate);
    // secretStr#席别代码|，每个 (车次, 席别) 一段；只取第一趟车会漏掉当天其它车的票。
    QString secretList;
    for (const CandidateTrainInfo &train : dInfo.train) {
        if (train.secretStr.isEmpty() || train.seatType.isEmpty()) {
            continue;
        }
        QString item = train.secretStr;
        item.append('#');
        item.append(train.seatType[0]);
        item.append('|');
        secretList.append(item.toUtf8().toPercentEncoding());
    }
    if (secretList.isEmpty()) {
        logMessage(_("没有可候补的车次席别"));
        // 动作返回 false 时状态机走失败边，终态钩子会读这里的失败事实。
        recordFailure(m_context, core::FailureCategory::BusinessRejected,
                      _("没有可候补的车次席别"));
        return false;
    }
    QUrl url(_(CHECHFACE));
    ReqParam param;
    // 这条请求可能因瞬时错误重发：同一日期只保留一份，避免重试把候选日期叠成多份。
    bool replaced = false;
    for (CandidateDateInfo &existing : m_context.candidateInfo.diffDateTrain) {
        if (existing.date == dInfo.date) {
            existing = dInfo;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        m_context.candidateInfo.diffDateTrain.append(dInfo);
    }
    m_context.candidateInfo.submitSecretStr = secretList;
    param.put(_("secretList"), core::Encoded(secretList));
    param.put(_("_json_att"), QLatin1String(""));
    QList<std::pair<QString, QString>> headers;
    headers.append(std::pair<QString, QString>("If-Modified-Since", "0"));
    headers.append(std::pair<QString, QString>("Cache-Control", "no-cache"));
    http().send(HttpRequest::post(url, param, headers), reply([this](QNetworkReply *r) { checkFaceReply(r); }));
    netStatInc(ECANDIDATE);
    return true;
}

bool CandidateFlowController::submitCandidateOrderRequest()
{
    QUrl url(_(SUBMITCANDIDATEORDERQUEST));
    ReqParam param;

    param.put(_("secretList"), core::Encoded(m_context.candidateInfo.submitSecretStr));
    param.put(_("_json_att"), QLatin1String(""));
    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { submitCandidateOrderRequestReply(r); }));
    return true;
}

bool CandidateFlowController::passengerInitApi()
{
    QUrl url(_(PASSENGERINITAPI));
    ReqParam param;

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { passengerInitApiReply(r); }));
    return true;
}

bool CandidateFlowController::getCandidateQueueNum()
{
    QUrl url(_(CANDIDATEGETQUEUECOUNT));
    ReqParam param;

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { getCandidateQueueNumReply(r); }));
    return true;
}

bool CandidateFlowController::startCandidateDiffDateQueries()
{
    const QStringList dates = round().pendingCandidateDates;
    round().pendingCandidateDates.clear();
    for (const QString &date : dates) {
        queryDiffDateTicket(date);
    }
    return true;
}

QString CandidateFlowController::generateCandidateTicketInfo()
{
    // 读冻结的那份选择：流程开始之后界面再改乘车人也不影响本轮候补。
    const QStringList &selectedPassengerList = m_context.selection.passengerNames;
    int i, k;
    SessionData *sd = &this->sessionData;
    QString secretList;
    QString tmp, passType;

    m_context.candidateInfo.passengers.clear();
    for (i = 0; i < selectedPassengerList.size(); i++) {
        // 票类型#姓名#证件类型#证件号#EncStr#0;
        // P1-6：按稳定身份匹配，选择串形如 "张三(学生)"；先精确匹配 name(typeName)，
        // 再对纯姓名要求唯一命中，避免同名乘客错绑证件。
        const QString &key = selectedPassengerList[i];
        k = 0;
        int nameHits = 0;
        int lastNameHit = -1;
        for (; k < sd->passengers().size(); k++) {
            const PassengerInfo &p = sd->passengers()[k];
            if (key == p.passName + QLatin1Char('(') + p.passTypeName + QLatin1Char(')')) {
                break;
            }
            if (p.passName == key) {
                ++nameHits;
                lastNameHit = k;
            }
        }
        if (k >= sd->passengers().size() && nameHits == 1) {
            k = lastNameHit; // 纯姓名且唯一：兼容旧格式
        }
        if (k < sd->passengers().size()) {
            passType = config()->grabSetting.isStudent
                           ? sd->passengers()[k].passType
                           : (core::passengerTypeFromCode(sd->passengers()[k].passType)
                                      == core::PassengerType::Student
                                  ? core::passengerTypeCode(core::PassengerType::Adult)
                                  : sd->passengers()[k].passType);
            tmp.append(passType + '#');
            tmp.append(sd->passengers()[k].passName.toUtf8().toPercentEncoding());
            tmp.append('#');
            tmp.append(sd->passengers()[k].passIdTypeCode);
            tmp.append('#');
            tmp.append(sd->passengers()[k].passIdNo);
            tmp.append('#');
            tmp.append(sd->passengers()[k].allEncStr);
            tmp.append(_("#0;"));
        } else {
            continue;
        }
        secretList.append(tmp.toUtf8().toPercentEncoding());
        tmp.clear();
        m_context.candidateInfo.passengers.append(sd->passengers()[k].passName);
    }
    return secretList;
}

bool CandidateFlowController::confirmHB()
{
    QUrl url(_(CONFIRMHB));
    ReqParam param;

    param.put(_("passengerInfo"), core::Encoded(generateCandidateTicketInfo()));
    param.put(_("jzParam"), QLatin1String(""));
    param.put(_("hbTrain"), QLatin1String(""));
    param.put(_("lkParam"), QLatin1String(""));
    param.put(_("sessionId"), QLatin1String(""));
    param.put(_("sig"), QLatin1String(""));
    param.put(_("scene"), _("nc_login"));
    param.put(_("encryptedData"), QLatin1String(""));
    param.put(_("if_receive_wseat"), config()->candidateSetting.acceptNoSeat ? _("Y") : _("N"));
    param.put(_("realize_limit_time_diff"), QString::number(candidateEndMinutes()));
    int i, j, k;
    int count = 0;
    QString plans;
    QString seatType;
    QString acceptTrainDate;
    QString acceptTrainTime;
    QVector<QString> v;

    QString dispDate;
    QString dispTrain;
    QString dispSeat;
    QSet<QChar> seatCode;
    int totalTrain = 0;
    int totalSeat = 0;
    for (i = 0; i < m_context.candidateInfo.diffDateTrain.size(); i++) {
        struct CandidateDateInfo &trainDate = m_context.candidateInfo.diffDateTrain[i];
        dispDate += trainDate.date + ',';
    }
    if (!dispDate.isEmpty()) {
        dispDate.truncate(dispDate.size() - 1);
    }
    if (!m_context.candidateInfo.diffDateTrain.isEmpty()) {
        struct CandidateDateInfo &trainDate = m_context.candidateInfo.diffDateTrain[0];
        for (j = 0; j < trainDate.train.size(); j++) {
            if (j < 5) {
                dispTrain += trainDate.train[j].trainCode + ',';
            } else {
                break;
            }
        }
        totalTrain = static_cast<int>(trainDate.train.size() < 60 ? trainDate.train.size() : 60);
        if (!dispTrain.isEmpty()) {
            dispTrain.truncate(dispTrain.size() - 1);
        }
        if (!trainDate.train.isEmpty()) {
            for (k = 0; k < trainDate.train[0].seatType.size(); k++) {
                if (k < 3) {
                    dispSeat += core::SeatTypeCatalog::nameOfSubmitCode(trainDate.train[0].seatType[k]) + ',';
                }
                if (!seatCode.contains(trainDate.train[0].seatType[k])) {
                    seatCode.insert(trainDate.train[0].seatType[k]);
                }
            }
            totalSeat = static_cast<int>(seatCode.size());
            if (!dispSeat.isEmpty()) {
                dispSeat.truncate(dispSeat.size() - 1);
            }
        }
    }
    logMessage(_("正在确认候补日期%1的%2共%3趟车次, %4共%5个席别").arg(dispDate, dispTrain)
                        .arg(totalTrain)
                        .arg(dispSeat)
                        .arg(totalSeat));

    for (i = 0; i < m_context.candidateInfo.diffDateTrain.size(); i++) {
        struct CandidateDateInfo &trainDate = m_context.candidateInfo.diffDateTrain[i];
        for (j = 0; j < trainDate.train.size(); j++) {
            for (k = 0; k < trainDate.train[j].seatType.size(); k++) {
                // 第0个是前面已经提交过的
                if (i == 0 && j == 0 && k == 0)
                {
                    continue;
                }

                // secretStr,seatTypeCode#
                if (count < 60) {
                    plans.append(trainDate.train[j].secretStr);
                    plans.append(',');
                    plans.append(trainDate.train[j].seatType[k]);
                    plans.append('#');
                }
                count++;
            }
        }
        if (j) {
            QString date = trainDate.date;
            v.append(date.remove('-'));
        }
    }

    if (!m_context.candidateInfo.diffDateTrain.isEmpty() &&
        !m_context.candidateInfo.diffDateTrain[0].train.isEmpty()) {
        seatType.append(m_context.candidateInfo.diffDateTrain[0].train[0].seatType);
    }
    if (config()->candidateSetting.acceptNewTrain) {
        std::sort(v.begin(), v.end());
        for (auto &d : v) {
            acceptTrainDate.append(_("%1#").arg(d));
            acceptTrainTime.append(_("%1%2#").arg(config()->candidateSetting.extraCandidateStartHour, 2, 10, QChar('0'))
                                             .arg(config()->candidateSetting.extraCandidateEndHour, 2, 10, QChar('0')));
        }
    }
    // 备选日期的列车
    param.put(_("plans"), core::Encoded(plans.toUtf8().toPercentEncoding()));
    // 增开列车
    param.put(_("tmp_train_date"), core::Encoded(acceptTrainDate.toUtf8().toPercentEncoding()));
    param.put(_("tmp_train_time"), core::Encoded(acceptTrainTime.toUtf8().toPercentEncoding()));
    param.put(_("add_train_flag"), config()->candidateSetting.acceptNewTrain && !v.isEmpty() ? "Y" : _("N"));
    // 增开列车座位
    param.put(_("add_train_seat_type_code"), seatType);
    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { confirmHBReply(r); }));
    return true;
}

bool CandidateFlowController::requestCandidateQueue()
{
    QUrl url(_(CANDIDATEQUERYQUEUE));
    ReqParam param;

    http().send(HttpRequest::post(url, param), reply([this](QNetworkReply *r) { candidateQueryQueueReply(r); }));
    return true;
}
