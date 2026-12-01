#ifndef LOGINDIALOG_H
#define LOGINDIALOG_H
#include <QDialog>
#include <QLineEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QLabel>
#include <QComboBox>
#include "app/ui/widget/customlabel.h"
#include <QTabWidget>

namespace net { class NetworkExecutor; }
class NetEvents;
class ILoginService;
class ConfigData;

class LoginDialog : public QDialog
{
    Q_OBJECT
public:
    explicit LoginDialog(net::NetworkExecutor *executor, NetEvents *events, ILoginService *login, ConfigData *config, QWidget *parent = nullptr);
    ~LoginDialog();
    void setUp();
    // 登录客户端与界面之间的信号在本对话框内接线。
    void wireNetEvents();
    void tabIndexChanged(int index);
    void qrCodeLabelClicked();
    void selectQrCodeTab();
    void hideQrCodeTab();
    void showQrCodeTab();
    void selectPasswordTab();
    void smsRefreshLimit();
    void showSmsVerification();
    void hideSmsVerification();
    void hideUserNamePasswd();
    void showUserNamePasswd();
    void onLogin();
    void onSmsVerificationLogin();
    bool verifyInput();
    void reset();
    void qrCodeRefreshTimeout();
    void showLoadingQrCode();
    void showLoadedQrCode(const QVariantMap &varMap);
    void updateQrCodeStatus(int status);


public Q_SLOTS:
    void idCardNumLeTextChanged(const QString &text);
public:
    QTabWidget *tabWidget;
    QWidget *qrCodeWidget;
    QLabel *logoLabel;
    QLabel *userNameLa;
    QLineEdit *userNameLe;
    QLabel *passwdLa;
    QLineEdit *passwdLe;
    QCheckBox *keepPasswdCB;
    QLineEdit *idCardNumLe;
    QLineEdit *smsLe;
    QPushButton *smsPb;
    ClickLabel *qrCodeLabel;
    QLabel *tipsLabel;
    QLabel *remindLabel1;
    QLabel *remindLabel2;
    QPushButton *loginPb;
    QTimer *qrCodeRefreshTimer;
    QString qrCodeUuid;
    // 组装点注入，不再从单例取。
    net::NetworkExecutor *m_executor = nullptr;
    NetEvents *m_events = nullptr;
    ILoginService *m_login = nullptr;

    // 配置由调用方注入，对话框不再自取全局单例。
    ConfigData *m_config = nullptr;
};

#endif // LOGINDIALOG_H
