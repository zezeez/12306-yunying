#include "app/ui/widget/grabcontroller.h"

#include <QDateTime>
#include <QMessageBox>
#include <QRandomGenerator>
#include <QTime>
#include <QTimer>
#include <QSet>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <random>

#include "app/ui/dialog/settingdialog.h"
#include "app/ui/selectionmodel.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "core/domain/literals.h"
#include "core/domain/data_types.h"
#include "net/networkexecutor.h"
#include "net/iloginservice.h"
#include "net/orderflow/iorderflowservice.h"
#include "net/iloginservice.h"
#include "net/orderflow/iorderflowservice.h"

namespace app {

GrabController::GrabController(net::NetworkExecutor *executor, ILoginService *login, IOrderFlowService *orderFlow, ConfigData *config, SelectionModel *selection,
                               SettingDialog *settings, QWidget *dialogParent, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_login(login)
    , m_orderFlow(orderFlow)
    , m_config(config)
    , m_selection(selection)
    , m_settings(settings)
    , m_dialogParent(dialogParent)
{
    m_queryTimer = new QTimer(this);
    m_queryTimer->setInterval(1000);
    connect(m_queryTimer, &QTimer::timeout, this, &GrabController::doGrabTicket);

    m_fixedTimer = new QTimer(this);
    m_fixedTimer->setSingleShot(true);
    connect(m_fixedTimer, &QTimer::timeout, this, [this]() {
        m_fixedTimer->stop();
        enterGrabMode();
    });

    m_progressTimer = new QTimer(this);
    connect(m_progressTimer, &QTimer::timeout, this, [this]() {
        emit progressStepRequested(m_interval >> 3);
    });

    m_skipMaintenanceTimer = new QTimer(this);
    m_skipMaintenanceTimer->setSingleShot(true);
    connect(m_skipMaintenanceTimer, &QTimer::timeout, this, [this]() {
        toggle();
        // 12306 每日 23:30 后维护，避开后按 4 小时重新计时。
        m_skipMaintenanceTimer->setInterval(60 * 60 * 4 * 1000);
        m_skipMaintenanceTimer->start();
    });
}

void GrabController::toggle()
{
    UserConfig &uc = (*m_config).getUserConfig();

    if (!m_grabbing) {
        if (uc.staFromCode.isEmpty()) {
            emit logMessage(_("请先填写出发站！"));
            return;
        }
        if (uc.staToName.isEmpty()) {
            emit logMessage(_("请先填写到达站！"));
            return;
        }
        if (m_selection->passengers().isEmpty()) {
            emit logMessage(_("请先选择乘车人！"));
            return;
        }
        if (m_selection->trainList().isEmpty()) {
            emit logMessage(_("请先选择车次！"));
            return;
        }
        if (m_selection->seatTypes().isEmpty()) {
            emit logMessage(_("请先选择席别！"));
            return;
        }
        if (!promptBeforeStartGrab()) {
            return;
        }
        const QList<QString> candidateSeats = m_selection->seatTypes();
        const QSet<QString> candidateTrains = m_selection->trainSet();
        m_executor->post([orderFlow = m_orderFlow, candidateSeats, candidateTrains]() {
            orderFlow->setCandidateSelectionSnapshot(candidateSeats, candidateTrains);
        });
    }
    // 复位只在停止路径里做（stopTicketFlows 先派发 Cancelled，再 resetFlows），
    // 这里不能提前复位，否则取消事件会被丢掉，终态清理也不会执行。
    m_grabbing = !m_grabbing;
    prepareGrabTicket(m_grabbing);
}

void GrabController::prepareGrabTicket(bool status)
{
    if (status) {
        if ((*m_config).grabSetting.fixedTimeGrab) {
            QDateTime now = QDateTime::currentDateTime();
            QDateTime end(now);
            QStringList dateList = (*m_config).grabSetting.grabTicketDate.split('-');
            if (dateList.size() > 1) {
                end.setDate(QDate(now.date().year(), dateList[0].toInt(), dateList[1].toInt()));
            }
            end.setTime(QTime((*m_config).grabSetting.grabTicketHour,
                              (*m_config).grabSetting.grabTicketMinute,
                              (*m_config).grabSetting.grabTicketSecond));
            qint64 secs = now.secsTo(end);
            if (secs > 0) {
                m_fixedTimer->start(int(secs * 1000));
                emit logMessage(_("定时抢票模式，已设置定时抢票时间为%1").arg(end.toString(_("yyyy-MM-dd hh:mm:ss"))));
                if (m_settings->setQueryTicketMode(EFIXEDTIME)) {
                    emit logMessage(_("刷票模式已自动切换为定时抢票模式"));
                }
                emit pendingStateChanged(true);
                return;
            }
        }
        enterGrabMode();
        if (m_settings->isFixedTimeMode() && m_settings->setQueryTicketMode(ESHORTINTERVAL)) {
            emit logMessage(_("刷票模式已自动切换为默认模式"));
        }
        m_executor->post([login = m_login]() { login->getLoginConf(); });
    } else {
        if (m_fixedTimer->isActive()) {
            m_fixedTimer->stop();
            emit pendingStateChanged(false);
            return;
        }
        exitGrabMode();
    }
}

void GrabController::enterGrabMode()
{
    UserConfig &uc = (*m_config).getUserConfig();
    m_grabbing = true;

    m_queryTimer->setInterval(1000);
    m_queryTimer->start();
    m_progressTimer->start(100);
    m_interval = 1000;

    if (uc.showTicketPrice) {
        emit switchPriceDisplayRequested();
    }

    scheduleMaintenanceGuard();
    emit grabStateChanged(true);
}

void GrabController::exitGrabMode()
{
    m_executor->post([orderFlow = m_orderFlow]() { orderFlow->stopTicketFlows(); });

    m_grabbing = false;
    m_queryTimer->stop();
    m_progressTimer->stop();
    m_interval = 0;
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
    if (!m_grabbing) {
        return;
    }

    if (m_settings->isShortMode()) {
        m_interval = 3000;
    } else if (m_settings->isRandomMode()) {
        std::uniform_int_distribution<int> dist(2000, 6000);
        m_interval = dist(*QRandomGenerator::global());
    } else if (m_settings->isFixedTimeMode()) {
        ++m_fixedModeEntries;
        if (m_fixedModeEntries >= 15) {
            m_settings->setQueryTicketMode(ESHORTINTERVAL);
            m_fixedModeEntries = 0;
        }
        m_interval = 1000;
    } else if (m_settings->isCustomMode()) {
        m_interval = (*m_config).grabSetting.grabIntervalSeconds > 0
                         ? (*m_config).grabSetting.grabIntervalSeconds * 1000
                         : 1000;
    } else {
        m_interval = 3000;
    }

    m_queryTimer->setInterval(m_interval);
    m_progressTimer->setInterval(m_interval >> 3);
    emit progressMaximumChanged(m_interval);
    emit progressResetRequested();
    emit queryDue();
}

bool GrabController::promptBeforeStartGrab()
{
    QMessageBox msg;
    msg.setTextFormat(Qt::RichText);
    QMessageBox::StandardButton clicked = msg.information(m_dialogParent, tr("确认信息"),
                                                          grabPromptHtml(),
                                                          QMessageBox::Yes | QMessageBox::No,
                                                          QMessageBox::No);
    return clicked == QMessageBox::Yes;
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
    const QList<QString> &train = m_selection->trainList();
    int count = qMin(train.size(), 50);
    for (int i = 0; i < count; i++) {
        QString s = train[i];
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
