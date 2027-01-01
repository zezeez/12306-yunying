#ifndef LOGINDIALOG_H
#define LOGINDIALOG_H
#include <QDialog>
#include <QLineEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QLabel>
#include <QComboBox>
#include "app/views/widgets/customlabel.h"
#include <QTabWidget>

#include "core/domain/login_stage.h"
#include "core/login/login_fsm.h"
#include "core/protocol/qrcode.h"
#include "core/protocol/http_reply.h"

namespace net { class NetworkExecutor; }
class ILoginService;
class ConfigData;
namespace core { class ConfigService; }

class LoginDialog : public QDialog
{
    Q_OBJECT
public:
    explicit LoginDialog(net::NetworkExecutor *executor, ILoginService *login, const ConfigData *config,
                      core::ConfigService &configService, QWidget *parent = nullptr);
    ~LoginDialog();
    void setUp();
    // 登录客户端与界面之间的信号在本对话框内接线。
    void wireServiceEvents();
    void tabIndexChanged(int index);
    void qrCodeLabelClicked();
    void selectQrCodeTab();
    void hideQrCodeTab();
    void showQrCodeTab();
    void selectPasswordTab();
    void smsRefreshLimit();
    // 只有收到 ILoginService::smsRequestAccepted 后才启动倒计时。
    void startSmsCountdown();
    void showSmsVerification();
    void hideSmsVerification();
    void hideUserNamePasswd();
    void showUserNamePasswd();
    void onLogin();
    void onSmsVerificationLogin();
    bool verifyInput();
    void reset();
    // 登录请求在途：禁用主按钮并给出进行中文案，避免重复提交。
    void setLoginBusy(bool busy);
    void showLoadingQrCode();
    // 二维码已就绪：图片与轮询标识都在载荷里，不再自己摸字符串键。
    void showLoadedQrCode(const core::QrCodePayload &payload);
    void updateQrCodeStatus(int status);
    // 登录状态机终态事实：失败/取消时在扫码面板给出可见闭环。
    void applyLoginFlowState(core::loginflow::LoginFlowState state);

    // 事实 → 呈现：这三件事由网络层只发布"处于什么状态"的事实，
    // 不再直接指挥界面动作；怎么摆由本对话框决定。
    // 服务端是否支持扫码登录。
    void setQrCodeLoginAvailable(bool available);
    // 当前需要哪种凭据（账号密码 / 短信验证码）。
    void applyLoginStage(core::LoginStage stage);
    // 二维码是否正在获取中。
    void setQrCodeLoading(bool loading);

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
    QPushButton *passwdToggle = nullptr;
    QCheckBox *keepPasswdCB;
    QLineEdit *idCardNumLe;
    QLineEdit *smsLe;
    QPushButton *smsPb;
    QPushButton *smsBackPb = nullptr;
    ClickLabel *qrCodeLabel;
    QLabel *tipsLabel;
    QPushButton *qrRefreshPb = nullptr;
    // 最近一次取到的二维码原图（服务端回包原样）。"已扫码"态在它上面合成
    // 遮罩与确认图标；等待扫码/刷新状态时也用它还原干净的二维码。
    QPixmap m_qrBasePixmap;
    // 把原图缩放到 kQrCodeDisplaySize 的统一展示尺寸（按控件 DPR 取图），
    // 保证二维码正好填满固定边长的展示框且高分屏不发虚。
    QPixmap qrDisplayPixmap() const;
    QLabel *remindLabel1;
    QLabel *remindLabel2;
    QPushButton *loginPb;
    // 只表示"界面上已有二维码"，用于决定回到扫码页时请求取码还是恢复轮询；
    // 协议节奏（间隔、退避、停表、迟到回包）不在这里。
    bool m_qrCodeReady = false;
    // 短信倒计时按实例持有：挂对话框父树回收，计数不再用函数内 static 跨实例共享。
    QTimer *smsCountdownTimer = nullptr;
    int smsCountdown = 0;
    // 当前表单是否是短信验证码阶段：决定忙碌结束后按钮该叫“登陆”还是“提交”。
    bool m_smsStage = false;
    bool m_loginBusy = false;
    // 仅在密码登录提交时记录的提交时快照；扫码/短信登录成功不得用密码框
    // 里的未校验文本覆盖已保存的凭据。
    bool m_passwordLoginPending = false;
    QString m_submittedUser;
    QString m_submittedPassword;
    // 记住非忙碌时的页签，登录请求在途时禁止切页签。
    int m_tabIndex = 0;
    // 只有服务端确认发送成功才启动 60s 倒计时；请求在途时显示“发送中…”。
    bool m_smsSendConfirmed = false;
    // 组装点注入，不再从单例取。
    net::NetworkExecutor *m_executor = nullptr;
    ILoginService *m_login = nullptr;

    // 配置由调用方注入，对话框不再自取全局单例。
    const ConfigData *m_config = nullptr;
    core::ConfigService &m_configService;

private:
    // 停掉"加载中"的转圈动画（不动已经画出来的二维码）。
    void stopLoadingQrCode();
    // 统一复位短信验证 UI：停倒计时、恢复“获取验证码”文案与启用态、清错误提示。
    void resetSmsUi();
    // 统一把登录错误写进表单内联标签并播报，聚焦出错字段。
    void showFormError(QLabel *label, QWidget *focusField, const QString &message);
};

#endif // LOGINDIALOG_H
