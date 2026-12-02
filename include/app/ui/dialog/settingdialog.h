#ifndef SETTINGDIALOG_H
#define SETTINGDIALOG_H

#include <QDialog>
#include <QTabWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QLabel>
#include <QCheckBox>
#include "lib/smtp/include/smtp.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"

namespace net { class NetworkExecutor; }
class NetEvents;
namespace core { class LogBus; }
class ISupportService;
class ConfigData;

class SettingDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingDialog(net::NetworkExecutor *executor, NetEvents *events, core::LogBus *logBus, ISupportService *support, ConfigData *config, QWidget *parent = nullptr);
    net::NetworkExecutor *m_executor = nullptr;
    NetEvents *m_events = nullptr;
    core::LogBus *m_logBus = nullptr;
    ISupportService *m_support = nullptr;
    ~SettingDialog();
    // 邮件/微信通知/候补结束这几类网络事件由设置页自己订阅。
    void wireNetEvents();
    void commonSetting(QTabWidget *tab);
    void grabTicketSetting(QTabWidget *tab);
    void setUp();
    void setSelectedTrainNo();
    void setUnselectedTrainNo();
    void closeCandidate();
    void candidateSetting(QTabWidget *tab);
    void sendMailWork(const QString &mailMsg);
    void sendMail(const QString &mailMsg);
    void sendTestMail();
    void notifySetting(QTabWidget *tab);
    void wxNotifySetting(QTabWidget *tab);
    bool isShortMode();
    bool isRandomMode();
    bool isFixedTimeMode();
    bool isCustomMode();
    bool setQueryTicketMode(enum GRABTICKETMODEE mode);
    void sendWxNotify(const QString &msg);
    void sendWxNotifyReply(QVariantMap &varMap);
    void queryWxNotifyStatus();
    void queryWxNotifyStatusReply(QVariantMap &varMap);
    void paySetting(QTabWidget *tab);
    // 日志走 LogBus，与 net 层同一条通道，不再经 MainWindow 转发。
    void log(const QString &message);

signals:
    // 时间服务器变更后请求主窗口重新对时（应用级动作，不归设置页做）。
    void timeSyncRequested();

public:
    QVector<bool> trainTypeShowVec;
    QLabel *emailTestMsgLa;
    // 异步对象一律挂在对话框父树下：对话框销毁时自动回收，不再依赖回调兜底。
    QTimer *emailTestTimer = nullptr;
    SimpleSmtpEmail *smtpEmail = nullptr;

    QRadioButton *shortRb;
    QRadioButton *randomRb;
    QRadioButton *fixTimeRb;
    QRadioButton *customRb;

    QLabel *wxNotifyLabel;
    QString notifyPushId;
    QString notifyReadKey;
    QTimer *notifyStatusTimer = nullptr;

    QCheckBox *candidateCB;

    // 配置由主窗口注入：设置页读写的是同一份 ConfigData，不再自己取单例。
    ConfigData *m_config = nullptr;
};

#endif // SETTINGDIALOG_H
