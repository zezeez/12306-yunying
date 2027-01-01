#include "app/views/dialogs/logindialog.h"
#include "app/services/layout_metrics.h"
#include "app/services/theme.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/login/login_flow.h"
#include "core/domain/login_credentials.h"
#include "core/domain/literals.h"
#include "core/config/appconfig.h"
#include <utility>
#include "app/views/widgets/dpiaware.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iloginservice.h"
#include <QAccessible>
#include <QWidget>
#include <QTabWidget>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QSignalBlocker>
#include <QMessageBox>
#include <QPixmap>
#include <QCheckBox>
#include <QRect>
#include <QMovie>
#include <QComboBox>
#include <QLayout>
#include "version.h"

LoginDialog::LoginDialog(net::NetworkExecutor *executor, ILoginService *login, const ConfigData *config,
                         core::ConfigService &configService, QWidget *parent) :
    QDialog(parent),
    m_executor(executor), m_login(login),
    m_config(config), m_configService(configService)
{
    setWindowIcon(QIcon(_(":/icon/images/ticket.ico")));
}

LoginDialog::~LoginDialog()
{
}

void LoginDialog::setUp()
{
    tabWidget = new QTabWidget;
    core::ConfigService &setting = m_configService;

    QPixmap pixmap;
    pixmap.load(QStringLiteral(":/icon/images/yy.png"));
    logoLabel = new QLabel;
    logoLabel->setPixmap(pixmap);
    logoLabel->setAlignment(Qt::AlignCenter);

    userNameLa = new QLabel(tr("账号: "));
    userNameLe = new QLineEdit;
    userNameLa->setBuddy(userNameLe);
    userNameLe->setAccessibleName(tr("12306 账号"));
    passwdLa = new QLabel(tr("密码: "));
    passwdLe = new QLineEdit;
    passwdLa->setBuddy(passwdLe);
    passwdLe->setAccessibleName(tr("登录密码"));
    passwdLe->setEchoMode(QLineEdit::Password);

    // 密码框右侧的显隐开关。用文字按钮而不是额外图标，资源里没有眼睛图标，
    // 文字也顺便满足“颜色之外还有信息载体”的可访问性要求。
    passwdToggle = new QPushButton(tr("显示"));
    passwdToggle->setObjectName(QStringLiteral("linkButton"));
    passwdToggle->setCheckable(true);
    passwdToggle->setToolTip(tr("显示或隐藏密码"));
    passwdToggle->setAccessibleName(tr("显示或隐藏密码"));
    passwdToggle->setMinimumWidth(app::ui::kLoginPasswordToggleMinWidth);
    connect(passwdToggle, &QPushButton::toggled, this, [this](bool shown) {
        passwdLe->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        passwdToggle->setText(shown ? tr("隐藏") : tr("显示"));
    });

    // 错误提示不再固定成 200×20：中文长句、系统大字体和翻译都需要换行。
    remindLabel1 = new QLabel;
    remindLabel1->setObjectName(QStringLiteral("formError"));
    remindLabel1->setWordWrap(true);
    remindLabel1->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    remindLabel1->setMinimumHeight(app::ui::kRemindLabelMinHeight);

    // 账号框和密码框放进同一列，密码开关单独占第三列：
    // 两个 QLineEdit 共用列宽，长度天然相等，不再靠按钮宽度做算术预留。
    QGridLayout *fLayout = new QGridLayout;
    fLayout->setColumnStretch(1, 1);
    fLayout->setHorizontalSpacing(6);
    fLayout->setVerticalSpacing(15);
    fLayout->addWidget(logoLabel, 0, 0, 1, 3, Qt::AlignHCenter);
    fLayout->addWidget(userNameLa, 1, 0);
    fLayout->addWidget(userNameLe, 1, 1);
    fLayout->addWidget(passwdLa, 2, 0);
    fLayout->addWidget(passwdLe, 2, 1);
    fLayout->addWidget(passwdToggle, 2, 2);
    fLayout->addWidget(remindLabel1, 3, 0, 1, 3);

    // const ConfigData *configData = m_config;
    userNameLe->setPlaceholderText(tr("12306用户名/邮箱/手机号"));
    userNameLe->setFocus();
    // userNameLe->setText(loginInfo.account);
    passwdLe->setPlaceholderText(tr("密码"));
    // passwdLe->setText(loginInfo.passwd);
    keepPasswdCB = new QCheckBox;
    keepPasswdCB->setText(tr("记住密码"));

    QVBoxLayout *vLayout = new QVBoxLayout;
    // fLayout->addWidget(logoLabel);
    vLayout->addLayout(fLayout);
    QHBoxLayout *hLayout = new QHBoxLayout;
    hLayout->addWidget(keepPasswdCB);
    hLayout->setAlignment(Qt::AlignCenter);
    vLayout->addLayout(hLayout);

    // vLayout->addWidget(label);
    // vLayout->setMargin(20);

    smsLe = new QLineEdit;
    smsLe->setAccessibleName(tr("短信验证码"));
    smsLe->setPlaceholderText(tr("短信验证码"));
    idCardNumLe = new QLineEdit;
    idCardNumLe->setAccessibleName(tr("证件号后四位"));
    idCardNumLe->setPlaceholderText(tr("请输入登录账号绑定的证件号后4位"));
    connect(idCardNumLe, &QLineEdit::textChanged, this, &LoginDialog::idCardNumLeTextChanged);
    idCardNumLe->hide();
    smsPb = new QPushButton;
    smsPb->setText(tr("获取验证码"));
    connect(smsPb, &QPushButton::clicked, this, &LoginDialog::smsRefreshLimit);
    smsPb->hide();
    smsLe->hide();
    smsPb->setMinimumHeight(app::ui::kSmsInputMinHeight);
    smsLe->setMinimumHeight(app::ui::kSmsInputMinHeight);
    idCardNumLe->setMinimumHeight(app::ui::kSmsInputMinHeight);
    smsBackPb = new QPushButton(tr("返回密码登录"));
    smsBackPb->setObjectName(QStringLiteral("linkButton"));
    smsBackPb->hide();
    // 短信阶段提供明确返回出口，并显式退出服务端的 WaitingSms 状态机，
    // 否则后续密码/扫码登录都会被拒绝且文案误导。
    connect(smsBackPb, &QPushButton::clicked, this, [this]() {
        m_executor->post([login = m_login]() { login->exitSmsWaiting(); });
        resetSmsUi();
        setLoginBusy(false);
        hideSmsVerification();
        showUserNamePasswd();
    });
    // 短信阶段 2×2 网格：证件号框与验证码框共用同一列宽（与密码页两个输入框
    // 共列的做法一致），"返回密码登录"与"获取验证码"对齐在右列，四个控件两行对齐。
    QGridLayout *smsLayout = new QGridLayout;
    smsLayout->setColumnStretch(0, 1);
    smsLayout->setHorizontalSpacing(6);
    smsLayout->addWidget(idCardNumLe, 0, 0);
    smsLayout->addWidget(smsBackPb, 0, 1, Qt::AlignLeft | Qt::AlignVCenter);
    smsLayout->addWidget(smsLe, 1, 0);
    smsLayout->addWidget(smsPb, 1, 1);
    vLayout->addLayout(smsLayout);
    remindLabel2 = new QLabel;
    remindLabel2->setObjectName(QStringLiteral("formError"));
    remindLabel2->setWordWrap(true);
    remindLabel2->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    remindLabel2->setMinimumHeight(app::ui::kRemindLabelMinHeight);
    vLayout->addWidget(remindLabel2);
    vLayout->addStretch();

    loginPb = new QPushButton;
    // button->setText(tr("刷新"));
    // connect(button, &QPushButton::clicked, this, &MainWindow::refreshVarificationImage);
    // hLayout->addWidget(button);
    // hLayout->addStretch();

    // button = new QPushButton;
    loginPb->setText(tr("登录"));
    loginPb->setObjectName(QStringLiteral("primaryButton"));
    loginPb->setMinimumHeight(app::ui::kLoginButtonMinHeight);
    loginPb->setMinimumWidth(app::ui::kLoginButtonMinWidth);
    loginPb->setDefault(true);
    loginPb->setAutoDefault(true);
    connect(loginPb, &QPushButton::clicked, this, &LoginDialog::onLogin);
    hLayout = new QHBoxLayout;
    hLayout->addStretch();
    hLayout->addWidget(loginPb);
    hLayout->addStretch();

    bool checked = setting.value(core::kLoginKeepPasswd, false).value<bool>();
    if (checked) {
        QString text = setting.value(core::kLoginUsername, QString()).value<QString>();
        userNameLe->setText(text);
        text = setting.value(core::kLoginPasswd, QString()).value<QString>();
        if (!text.isEmpty()) {
            // value() 在持久化层已经解码：拿到的就是明文，直接回填控件。
            // 旧格式（纯 SM4）的兼容与升级也由那一层统一处理，这里不再解密。
            passwdLe->setText(text);
        }
        loginPb->setFocus();
    }
    keepPasswdCB->setChecked(checked);
    connect(keepPasswdCB, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kLoginKeepPasswd, checked);
        if (!checked) {
            // 取消勾选必须真的把已落盘的密文删掉。失效场景：只改布尔值，
            // 密码一直躺在 QSettings 里，用户以为"不再记住"了。
            setting.remove(core::kLoginPasswd);
            setting.remove(core::kLoginUsername);
        }
    });

    vLayout->addLayout(hLayout);
    vLayout->setAlignment(Qt::AlignHCenter);

    // nHelper->getVarificationImage();

    QWidget *widget = new QWidget;
    widget->setLayout(vLayout);
    tabWidget->addTab(widget, tr("密码登录"));

    qrCodeLabel = new ClickLabel;
    // 专属 objectName：QSS 里对 #qrCodeLabel 关掉外框与悬停/焦点底色，
    // 二维码以纯图呈现（点击刷新的键盘可达性由 accessibleName 与提示链接兜底）。
    qrCodeLabel->setObjectName(QStringLiteral("qrCodeLabel"));
    qrCodeLabel->setAccessibleName(tr("登录二维码"));
    qrCodeLabel->setToolTip(tr("点击二维码重新获取"));
    tipsLabel = new QLabel;
    // 固定展示位边长：二维码图缩放到同一尺寸，图与框一致；
    // 若不固定，布局会把标签横向拉伸到对话框内容宽，框比图大。
    qrCodeLabel->setFixedSize(app::ui::kQrCodeDisplaySize, app::ui::kQrCodeDisplaySize);
    qrCodeLabel->setAlignment(Qt::AlignCenter);
    tipsLabel->setAlignment(Qt::AlignCenter);
    tipsLabel->setObjectName(QStringLiteral("qrTips"));
    tipsLabel->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    tipsLabel->setFocusPolicy(Qt::TabFocus);
    connect(tipsLabel, &QLabel::linkActivated, this, [this](const QString &link) {
        if (link == QStringLiteral("refresh")) {
            qrCodeLabelClicked();
        }
    });
    vLayout = new QVBoxLayout;
    // 固定尺寸控件必须显式水平居中：默认对齐会把它放在单元格左上角，
    // 与下方全宽居中的提示文字错位。
    vLayout->addWidget(qrCodeLabel, 0, Qt::AlignHCenter);
    vLayout->addWidget(tipsLabel);
    // 扫码面板显式刷新入口，失效/拒绝/取消后用户可立即重取二维码。
    qrRefreshPb = new QPushButton(tr("刷新二维码"));
    qrRefreshPb->setObjectName(QStringLiteral("linkButton"));
    qrRefreshPb->setAccessibleName(tr("刷新二维码"));
    qrRefreshPb->hide();
    connect(qrRefreshPb, &QPushButton::clicked, this, &LoginDialog::qrCodeLabelClicked);
    vLayout->addWidget(qrRefreshPb, 0, Qt::AlignCenter);
    vLayout->setAlignment(Qt::AlignCenter);
    qrCodeWidget = new QWidget;
    qrCodeWidget->setLayout(vLayout);
    tabWidget->addTab(qrCodeWidget, tr("扫码登录"));

    hLayout = new QHBoxLayout;
    hLayout->addWidget(tabWidget);
    setLayout(hLayout);
    // 宽度给到 380–420，高度由内容决定；不再用 300×300 的固定画布。
    setMinimumWidth(app::ui::kLoginDialogMinWidth);
    layout()->setSizeConstraint(QLayout::SetMinimumSize);
    resize(app::ui::kLoginDialogWidth, sizeHint().height());

    // 回车提交跟随当前按钮接的是哪个槽：密码页走 onLogin，短信页走短信校验。
    connect(userNameLe, &QLineEdit::returnPressed, loginPb, &QPushButton::click);
    connect(passwdLe, &QLineEdit::returnPressed, loginPb, &QPushButton::click);
    connect(idCardNumLe, &QLineEdit::returnPressed, loginPb, &QPushButton::click);
    connect(smsLe, &QLineEdit::returnPressed, loginPb, &QPushButton::click);

    connect(tabWidget, &QTabWidget::currentChanged, this, &LoginDialog::tabIndexChanged);
    connect(qrCodeLabel, &ClickLabel::clicked, this, &LoginDialog::qrCodeLabelClicked);

    // 轮询节奏归 LoginClient/登录状态机：这里只记"界面上是否已有二维码"，
    // 不持有定时器、不决定间隔、不在回包里停表。
    m_qrCodeReady = false;
    // show();

    setWindowTitle(tr("云映 ") + tr(THISVERSION));
}

void LoginDialog::tabIndexChanged(int index)
{
    if (m_loginBusy) {
        // 登录/取码请求在途时不许切页签，避免忙碌态与在途二维码请求被误清。
        QSignalBlocker blocker(tabWidget);
        tabWidget->setCurrentIndex(m_tabIndex);
        const QString reason = tr("登录请求处理中，请稍候切换");
        if (m_tabIndex == 1) {
            tipsLabel->setTextFormat(Qt::PlainText);
            tipsLabel->setText(reason);
        } else {
            remindLabel2->setText(reason);
        }
        return;
    }
    m_tabIndex = index;
    if (index == 1) {
        // 用户回到扫码页：已有二维码就请求状态机恢复轮询（是否排期由它决定），
        // 还没有则发起一次取码。视图不碰定时器。
        if (m_qrCodeReady) {
            m_executor->post([login = m_login]() { login->resumeQrPolling(); });
        } else {
            m_executor->post([login = m_login]() { login->createQrCode(); });
        }
        return;
    }

    // 离开二维码页时 Poll 已被取消，界面上这张码不再可续用；必须同步清掉
    // "已就绪"标记，否则切回来会投递 Idle 下非法的 resumeQrPolling()，既不刷新图
    // 也拿不到新码。回到二维码页会走 createQrCode() 重新取码。
    m_qrCodeReady = false;
    // 切到密码/短信页：先退出扫码态回 Idle，使 BeginPassword/BeginSms
    // 入口可达；否则状态停在 PollingQr，点"登录"被状态机拒绝且无回执，按钮
    // 永久停在"登录中…"。exitQrPolling 内部会先 CancelQrPoll 作废在途回包。
    m_executor->post([login = m_login]() { login->exitQrPolling(); });
}

void LoginDialog::qrCodeLabelClicked()
{
    m_executor->post([login = m_login]() { login->createQrCode(); });
}

void LoginDialog::selectQrCodeTab()
{
    tabWidget->setCurrentIndex(1);
}

void LoginDialog::hideQrCodeTab()
{
    if (tabWidget->count() == 2) {
        // 页签移除前先停掉加载动画并释放 QMovie：removeTab 不会销毁 widget，
        // 留在 label 上的 movie 会继续播放且无人释放（QMovie 泄漏）。
        stopLoadingQrCode();
        tabWidget->setCurrentIndex(0);
        tabWidget->removeTab(1);
        m_qrCodeReady = false;
        // 扫码入口被服务端关掉：通知状态机取消轮询，不再有界面可呈现。
        m_executor->post([login = m_login]() { login->pauseQrPolling(); });
    }
}

void LoginDialog::showQrCodeTab()
{
    if (tabWidget->count() == 1) {
        tabWidget->addTab(qrCodeWidget, tr("扫码登录"));
        tabWidget->setCurrentIndex(1);
    }
}

void LoginDialog::selectPasswordTab()
{
    tabWidget->setCurrentIndex(0);
}

void LoginDialog::smsRefreshLimit()
{
    // 点击只投递命令并暂时禁用按钮；倒计时必须等服务端确认成功的事实
    // 回来再启动，避免"显示已发送 60s、实际请求被静默拒绝"。
    m_smsSendConfirmed = false;
    smsPb->setText(tr("发送中…"));
    smsPb->setDisabled(true);
    smsLe->setFocus();
    const QString smsIdCard = idCardNumLe->text().trimmed();
    m_executor->post([login = m_login, smsIdCard]() { login->sendSmsRequest(smsIdCard); });
}

void LoginDialog::resetSmsUi()
{
    // 倒计时中途返回/复位时必须停表并把按钮恢复成“获取验证码”，
    // 否则 idCardNumLeTextChanged() 因文案不是“获取验证码”而永久禁用按钮。
    m_smsSendConfirmed = false;
    if (smsCountdownTimer != nullptr) {
        smsCountdownTimer->stop();
        smsCountdownTimer->deleteLater();
        smsCountdownTimer = nullptr;
    }
    smsCountdown = 0;
    if (smsPb != nullptr) {
        smsPb->setText(tr("获取验证码"));
        // 与 idCardNumLeTextChanged() 同口径：证件号后 4 位就绪即可点。
        smsPb->setEnabled(idCardNumLe != nullptr && idCardNumLe->text().length() == 4);
    }
    if (remindLabel2 != nullptr) {
        remindLabel2->clear();
    }
}

void LoginDialog::startSmsCountdown()
{
    // 状态机接受请求只是"发送中"，未收到服务端成功回执前不起 60s 倒计时。
    if (!m_smsSendConfirmed) {
        if (smsPb != nullptr) {
            smsPb->setText(tr("发送中…"));
            smsPb->setDisabled(true);
        }
        return;
    }
    // 每次接受重建一份倒计时：先回收上一轮，避免多个 timer 并发改写按钮文案。
    if (smsCountdownTimer) {
        smsCountdownTimer->stop();
        smsCountdownTimer->deleteLater();
        smsCountdownTimer = nullptr;
    }
    smsCountdown = 60;
    smsCountdownTimer = new QTimer(this);
    smsCountdownTimer->setInterval(1000);
    connect(smsCountdownTimer, &QTimer::timeout, this, [this]() {
        if (--smsCountdown <= 0) {
            if (idCardNumLe->text().trimmed().length() == 4) {
                smsPb->setEnabled(true);
            }
            smsPb->setText(tr("获取验证码"));
            smsCountdownTimer->stop();
            smsCountdownTimer->deleteLater();
            smsCountdownTimer = nullptr;
        } else {
            smsPb->setText(tr("%1 秒后重试").arg(smsCountdown));
        }
    });
    smsPb->setText(tr("%1 秒后重试").arg(smsCountdown));
    smsPb->setDisabled(true);
    smsCountdownTimer->start();
}

void LoginDialog::idCardNumLeTextChanged(const QString &text)
{
    if (text.length() == 4 && smsPb->text() == tr("获取验证码")) {
        smsPb->setEnabled(true);
    } else {
        smsPb->setDisabled(true);
    }
}

void LoginDialog::showSmsVerification()
{
    // 再次进入验证码阶段时先把上一轮残留的倒计时/文案/错误提示清干净。
    resetSmsUi();

    QWidget *widget = tabWidget->widget(0);
    QVBoxLayout *vLayout = static_cast<QVBoxLayout *>(widget->layout());

    m_smsStage = true;
    loginPb->setText(tr("提交"));
    disconnect(loginPb, &QPushButton::clicked, nullptr, nullptr);
    connect(loginPb, &QPushButton::clicked, this, &LoginDialog::onSmsVerificationLogin);
    setLoginBusy(false);
    idCardNumLe->setPlaceholderText(tr("请输入登录账号绑定的证件号后4位"));
    smsLe->setPlaceholderText(tr("短信验证码"));

    idCardNumLe->show();
    idCardNumLe->setFocus();
    smsLe->show();
    smsPb->show();
    if (smsBackPb != nullptr) {
        smsBackPb->show();
    }
    selectPasswordTab();
    vLayout->setAlignment(Qt::AlignHCenter);
}

void LoginDialog::hideSmsVerification()
{
    resetSmsUi();
    m_smsStage = false;
    loginPb->setText(tr("登录"));
    disconnect(loginPb, &QPushButton::clicked, nullptr, nullptr);
    connect(loginPb, &QPushButton::clicked, this, &LoginDialog::onLogin);
    setLoginBusy(false);
    idCardNumLe->hide();
    smsLe->hide();
    smsPb->hide();
    if (smsBackPb != nullptr) {
        smsBackPb->hide();
    }
    selectPasswordTab();
}

void LoginDialog::hideUserNamePasswd()
{
    // logoLabel->hide();

    userNameLa->hide();
    userNameLe->hide();
    passwdLa->hide();
    passwdLe->hide();
    passwdToggle->hide();

    remindLabel1->hide();
    keepPasswdCB->hide();
}

void LoginDialog::showUserNamePasswd()
{
    // logoLabel->show();

    userNameLa->show();
    userNameLe->show();
    passwdLa->show();
    passwdLe->show();
    passwdToggle->show();

    remindLabel1->show();
    keepPasswdCB->show();
}

void LoginDialog::onLogin()
{
    if (verifyInput() == false)
    {
        return;
    }

    // 凭据已由 verifyInput() 经 ConfigService 单一入口写入（秘密字段在那里加密）。
    // "记住密码"只决定 saveToStore() 是否把它们留在磁盘上：这里不能再 remove()，
    // 否则会在 post() 发布快照前把模型里的凭据清掉，网络层拿到空账号密码。
    setLoginBusy(true);
    // 冻结提交时的账号/密码快照：登录成功回执到达时可能已被用户改写或走的是扫码页。
    m_passwordLoginPending = true;
    m_submittedUser = userNameLe->text();
    m_submittedPassword = passwdLe->text();
    m_executor->post([login = m_login]() { login->onLogin(); });
}

void LoginDialog::onSmsVerificationLogin()
{
    if (idCardNumLe->text().trimmed().length() != 4) {
        showFormError(remindLabel2, idCardNumLe, tr("请输入正确的登录账号绑定的证件号后4位"));
        return;
    }
    QString verification_code = smsLe->text().trimmed();
    if (verification_code.isEmpty()) {
        showFormError(remindLabel2, smsLe, tr("请输入验证码"));
        return;
    }
    if (verification_code.length() != 6) {
        showFormError(remindLabel2, smsLe, tr("请输入正确的验证码"));
        return;
    }
    showFormError(remindLabel2, nullptr, QString());
    setLoginBusy(true);
    const QString &smsCode = verification_code;
    m_executor->post([login = m_login, smsCode]() { login->onSmsVerificationLogin(smsCode); });
}

void LoginDialog::setLoginBusy(bool busy)
{
    m_loginBusy = busy;
    loginPb->setEnabled(!busy);
    loginPb->setText(busy ? tr("登录中…") : (m_smsStage ? tr("提交") : tr("登录")));
}

void LoginDialog::showFormError(QLabel *label, QWidget *focusField, const QString &message)
{
    if (label == nullptr) {
        return;
    }
    label->setText(message);
    label->setProperty("error", !message.isEmpty());
    app::theme::repolish(label);
    label->setAccessibleDescription(message);
    if (!message.isEmpty()) {
        if (focusField != nullptr) {
            focusField->setFocus();
        }
        // 动态校验错误主动播报给辅助技术。
        if (QAccessible::isActive()) {
            QAccessibleEvent event(label, QAccessible::Alert);
            QAccessible::updateAccessibility(&event);
        }
    }
}

bool LoginDialog::verifyInput()
{
    // 用户名裁剪、密码原样保留：规则归 core 的 LoginCredentials DTO，
    // 视图只把两个输入框的文本原样交出去。
    const core::LoginCredentials credentials =
        core::LoginCredentials::fromRawInput(userNameLe->text(), passwdLe->text());
    if (!core::loginflow::isValidUserName(credentials.userName)) {
        // 与 12306 页面一致：用户名、手机号或邮箱，空值也在这里被拒。
        showFormError(remindLabel1, userNameLe, tr("请输入正确的用户名、手机号或邮箱！"));
        return false;
    }
    if (!core::loginflow::isValidPassword(credentials.password)) {
        showFormError(remindLabel1, passwdLe, tr("密码长度不能少于6位！"));
        return false;
    }
    showFormError(remindLabel1, nullptr, QString());
    // 凭据经 ConfigService 单一入口写入：秘密字段在持久化层加密，模型同步
    // 与快照发布也都在同一处完成。未勾选"记住密码"时 saveToStore() 会在整份
    // 提交时清掉磁盘上的键，但模型里仍保留本次登录要用的明文。
    m_configService.setCredentials(credentials);
    return true;
}

void LoginDialog::reset()
{
    // 重开登录框时同步退出可能卡住的 WaitingSms 状态，避免本会话无法登录。
    m_executor->post([login = m_login]() { login->exitSmsWaiting(); });
    resetSmsUi();
    setLoginBusy(false);
    remindLabel1->clear();
    if (smsLe != nullptr) {
        smsLe->clear();
    }
    if (idCardNumLe != nullptr) {
        idCardNumLe->clear();
    }
    // 不复用上次明文密码与「显示」开关；勾选「记住密码」时按配置重新回填。
    if (passwdLe != nullptr) {
        passwdLe->clear();
    }
    if (passwdToggle != nullptr) {
        const QSignalBlocker blocker(passwdToggle);
        passwdToggle->setChecked(false);
        passwdToggle->setText(tr("显示"));
    }
    if (passwdLe != nullptr) {
        passwdLe->setEchoMode(QLineEdit::Password);
    }
    if (keepPasswdCB != nullptr && keepPasswdCB->isChecked()) {
        const QString savedUser = m_configService.value(core::kLoginUsername, QString()).toString();
        const QString savedPasswd = m_configService.value(core::kLoginPasswd, QString()).toString();
        if (!savedUser.isEmpty() && userNameLe != nullptr) {
            userNameLe->setText(savedUser);
        }
        if (!savedPasswd.isEmpty() && passwdLe != nullptr) {
            passwdLe->setText(savedPasswd);
        }
    }
    if (passwdLe != nullptr) {
        passwdLe->setFocus();
    }
    // 无条件清理短信验证态：即使当前在二维码页签，也不能把短信表单和
    // onSmsVerificationLogin 连接残留到密码页签。
    m_passwordLoginPending = false;
    hideSmsVerification();
    if (tabWidget->currentIndex() == 0) {
        showUserNamePasswd();
    } else {
        m_executor->post([login = m_login]() { login->createQrCode(); });
    }
}

void LoginDialog::showLoadingQrCode()
{
    // 扫码页签可能已经被移除（服务端不支持扫码登录）：没有页签就没有动画可停。
    if (tabWidget->count() < 2) {
        return;
    }
    QWidget *widget = tabWidget->widget(1);
    QVBoxLayout *vLayout = static_cast<QVBoxLayout *>(widget->layout());
    QLabel *label = static_cast<QLabel *>(vLayout->itemAt(0)->widget());
    QMovie *movie = label->movie();
    if (!movie) {
        // 父对象设为 label：QLabel::setMovie 不接管所有权，显式给 parent
        // 才能在 dialog 于加载中被销毁时级联释放，避免确定性泄漏。
        movie = new QMovie(_(":/icon/images/loading.gif"), QByteArray(), label);
        label->setMovie(movie);
        movie->start();
    } else {
        movie->stop();
        movie->start();
    }
    // 清掉上一轮的静态图（失效图/已扫码合成图/二维码原图），确保 movie
    // 帧真正成为显示内容——带着旧 pixmap 时加载态可能渲染成空白或旧图。
    label->setPixmap(QPixmap());
    tipsLabel->setText(tr("加载中…"));
    qrCodeLabel->setToolTip(tr("点击二维码重新获取"));
}

void LoginDialog::stopLoadingQrCode()
{
    if (tabWidget->count() < 2) {
        return;
    }
    QWidget *widget = tabWidget->widget(1);
    QVBoxLayout *vLayout = static_cast<QVBoxLayout *>(widget->layout());
    ClickLabel *label = static_cast<ClickLabel *>(vLayout->itemAt(0)->widget());
    QMovie *movie = label->movie();
    if (movie) {
        label->setMovie(nullptr);
        movie->stop();
        delete movie;
    }
}

// 服务端是否支持扫码登录：界面据此决定要不要给出扫码入口。
// 两个方向都是幂等的：重复收到同一个事实不会多出页签、也不会误删。
void LoginDialog::setQrCodeLoginAvailable(bool available)
{
    if (available) {
        showQrCodeTab();
    } else {
        hideQrCodeTab();
    }
}

// 当前需要哪种凭据：界面自己决定怎么呈现。
//
// 网络层只发布"当前处于哪个阶段"这一事实，不再直接发
// "隐藏账号密码""显示短信验证"之类的界面命令；控件摆法归界面自己决定。
void LoginDialog::applyLoginStage(core::LoginStage stage)
{
    if (stage == core::LoginStage::SmsVerification) {
        hideUserNamePasswd();
        showSmsVerification();
        return;
    }
    hideSmsVerification();
    showUserNamePasswd();
}

// 二维码是否正在获取中。
void LoginDialog::setQrCodeLoading(bool loading)
{
    if (loading) {
        showLoadingQrCode();
        if (qrRefreshPb != nullptr) {
            qrRefreshPb->hide();
        }
        return;
    }
    stopLoadingQrCode();
    if (qrRefreshPb != nullptr && tabWidget->currentIndex() == 1 && !m_qrCodeReady) {
        qrRefreshPb->show();
    }
}

QPixmap LoginDialog::qrDisplayPixmap() const
{
    // 服务端 qr64 接口回包只有几十像素，直接显示既小又与外框不齐。
    // 统一缩放到展示位边长，并按控件 DPR 生成物理像素，高分屏不发虚。
    const qreal dpr = devicePixelRatioF();
    const int target = qRound(app::ui::kQrCodeDisplaySize * dpr);
    QPixmap out = m_qrBasePixmap.scaled(target, target, Qt::KeepAspectRatio,
                                       Qt::SmoothTransformation);
    out.setDevicePixelRatio(dpr);
    return out;
}

void LoginDialog::showLoadedQrCode(const core::QrCodePayload &payload)
{
    if (tabWidget->count() < 2) {
        return;
    }
    // 二维码图与提示文字都是类成员（qrCodeLabel/tipsLabel），直接用成员，
    // 不再从布局反查局部变量——避免隐藏类成员的 C4458 警告。
    stopLoadingQrCode();
    QPixmap pixMap;
    pixMap.loadFromData(payload.image);
    // 留存原图：等待态还原、刷新时复用它重绘展示尺寸。
    m_qrBasePixmap = std::move(pixMap);
    qrCodeLabel->setPixmap(qrDisplayPixmap());
    tipsLabel->setTextFormat(Qt::PlainText);
    tipsLabel->setText(tr("打开 12306 APP 扫描二维码"));
    qrCodeLabel->setToolTip(QString());
    if (qrRefreshPb != nullptr) {
        qrRefreshPb->hide();
    }
    m_qrCodeReady = true;
    // 轮询由网络层的状态机在"取码成功"边上自行排期；界面只消费这张图。
    Q_UNUSED(payload.uuid);
}

void LoginDialog::updateQrCodeStatus(int status)
{
    QPixmap pixMap;

    // 0：未识别、
    // 1：已识别，暂未授权（未点击授权或不授权）、
    // 2：登录成功，（已识别且已授权）、
    // 3：已失效、
    // 5系统异常
    // 扫码面板四态（加载/待扫/已扫待确认/失效或失败）各有明确文案与刷新入口。
    switch (status) {
    case 0:
        // 还原干净的二维码：上一轮可能停在"已扫码"合成图上。
        if (!m_qrBasePixmap.isNull()) {
            qrCodeLabel->setPixmap(qrDisplayPixmap());
        }
        tipsLabel->setTextFormat(Qt::PlainText);
        tipsLabel->setText(tr("等待扫码，请使用 12306 APP 扫描二维码"));
        qrCodeLabel->setToolTip(QString());
        if (qrRefreshPb != nullptr) {
            qrRefreshPb->hide();
        }
        break;
    case 1: {
        // 已识别暂未授权：与 master 版一致，二维码替换为整版手机确认图，
        // 提示文字引导用户到手机上确认。等比缩放到展示框尺寸，
        // 素材 login-success.png 是 132x224 非正方形，居中留边。
        const qreal dpr = qrCodeLabel->devicePixelRatioF() > 0
                              ? qrCodeLabel->devicePixelRatioF() : 1.0;
        const int phys = qRound(app::ui::kQrCodeDisplaySize * dpr);
        const QPixmap iconSrc(QStringLiteral(":/icon/images/login-success.png"));
        QPixmap icon = iconSrc.scaled(phys, phys, Qt::KeepAspectRatio,
                                      Qt::SmoothTransformation);
        icon.setDevicePixelRatio(dpr);
        qrCodeLabel->setPixmap(icon);
        tipsLabel->setTextFormat(Qt::PlainText);
        tipsLabel->setText(tr("已扫码，请在 12306 APP 上点击确认"));
        if (qrRefreshPb != nullptr) {
            qrRefreshPb->hide();
        }
        break;
    }
    case 2:
        // 手机端已授权：停止呈现二维码。停表与推进流程是状态机的事。
        tipsLabel->setTextFormat(Qt::PlainText);
        tipsLabel->setText(tr("已在手机端确认，正在完成登录…"));
        m_qrCodeReady = false;
        if (qrRefreshPb != nullptr) {
            qrRefreshPb->hide();
        }
        break;
    case 3:
    case 5:
    default:
        // 二维码失效图配套 @2x 资源，按控件 DPR 取图避免在 150%/200% 下发虚。
        pixMap = app::dpiAwarePixmap(QStringLiteral(":/icon/images/qrcode_invalid.png"),
                                     qrCodeLabel, 128);
        qrCodeLabel->setPixmap(pixMap);
        tipsLabel->setTextFormat(Qt::RichText);
        // 去掉内联写死色，改用随主题更新的 QPalette::Link 配色。
        tipsLabel->setText(status == 5
            ? tr("<a href='refresh'>系统错误，点击刷新</a>")
            : tr("<a href='refresh'>二维码已失效，点击刷新</a>"));
        qrCodeLabel->setToolTip(tr("点击二维码重新获取"));
        m_qrCodeReady = false;
        if (qrRefreshPb != nullptr) {
            qrRefreshPb->show();
        }
        break;
    }
}

void LoginDialog::applyLoginFlowState(core::loginflow::LoginFlowState state)
{
    // FSM 失败/取消终态必须在扫码面板可见，并允许立即重试。
    if (state != core::loginflow::LoginFailed && state != core::loginflow::LoginCancelled) {
        return;
    }
    setLoginBusy(false);
    if (tabWidget->currentIndex() != 1) {
        return;
    }
    // 失败/取消终态不能再留空白框：放失效图占位（与二维码失效同一视觉语言），
    // 提示文字与刷新按钮承担具体引导。
    qrCodeLabel->setPixmap(app::dpiAwarePixmap(
        QStringLiteral(":/icon/images/qrcode_invalid.png"), qrCodeLabel, 128));
    tipsLabel->setTextFormat(Qt::PlainText);
    tipsLabel->setText(state == core::loginflow::LoginCancelled
                           ? tr("扫码登录已取消，点击“刷新二维码”重试")
                           : tr("登录失败，请刷新二维码或改用密码登录"));
    m_qrCodeReady = false;
    if (qrRefreshPb != nullptr) {
        qrRefreshPb->show();
    }
}



// 登录流程与界面之间的信号在这里接线。失效场景：散在主窗口里，主窗口因此需要知道
// 二维码/短信/账号密码三种登录方式各自的控件。
//
// 网络层只发事实：当前处于哪个登录阶段、服务端是否支持扫码登录、二维码是否
// 就绪。摆成什么样由本对话框自己决定。
void LoginDialog::wireServiceEvents()
{
    ILoginService *client = m_login;
    connect(client, &ILoginService::qrCodeLoginAvailable, this, &LoginDialog::setQrCodeLoginAvailable,
            Qt::QueuedConnection);
    connect(client, &ILoginService::loginStageChanged, this, &LoginDialog::applyLoginStage,
            Qt::QueuedConnection);
    connect(client, &ILoginService::qrCodeLoadingChanged, this, &LoginDialog::setQrCodeLoading,
            Qt::QueuedConnection);
    connect(client, &ILoginService::qrCodeReceived, this, &LoginDialog::showLoadedQrCode,
            Qt::QueuedConnection);
    connect(client, &ILoginService::qrCodeStatusChanged, this, &LoginDialog::updateQrCodeStatus, Qt::QueuedConnection);
    connect(client, &ILoginService::loginFlowStateChanged, this, &LoginDialog::applyLoginFlowState,
            Qt::QueuedConnection);
    connect(client, &ILoginService::loginReminderChanged, this, [this](const QString &message) {
        showFormError(remindLabel2, nullptr, message);
        // 有回执就说明这一次请求已经结束，按钮必须能再次点击。
        if (!message.isEmpty()) {
            setLoginBusy(false);
        }
    }, Qt::QueuedConnection);
    // 只有明确的账号/密码被拒才删除已存密码并同步取消勾选；
    // 弱网/超时/扫码取码失败不得删掉用户此前验证过的正确密码。
    connect(client, &ILoginService::loginCredentialsRejected, this, [this]() {
        m_configService.remove(core::kLoginPasswd);
        m_configService.remove(core::kLoginUsername);
        if (keepPasswdCB != nullptr && keepPasswdCB->isChecked()) {
            const QSignalBlocker blocker(keepPasswdCB);
            keepPasswdCB->setChecked(false);
        }
    }, Qt::QueuedConnection);
    // 登录错误统一写表单内联标签并播报，不再连弹模态框盖过真实原因。
    // 关闭/取消登录框时退出可能卡住的等待短信态，避免本会话无法再登录。
    connect(this, &QDialog::rejected, this, [this]() {
        m_executor->post([login = m_login]() { login->exitSmsWaiting(); });
    });
    connect(client, &ILoginService::loginMessage, this, [this](const QString &message) {
        setLoginBusy(false);
        if (message.isEmpty()) {
            return;
        }
        // 登录失败先经 loginCredentialsRejected 决定凭据清理，这里只做内联呈现。
        // 终态兜底文案不得覆盖已发布的具体错误；同轮只显示一条最新文案。
        showFormError(m_smsStage ? remindLabel2 : remindLabel1, nullptr, message);
    }, Qt::QueuedConnection);
    connect(client, &ILoginService::loginSucceeded, this, [this]() {
        // 只有密码登录路径真正提交过的凭据才允许在成功后落盘；
        // 扫码/短信成功不清空也不读取密码框当前文本，避免未校验输入覆盖旧密码。
        if (m_passwordLoginPending) {
            const QString submittedUser = m_submittedUser;
            const QString submittedPassword = m_submittedPassword;
            m_passwordLoginPending = false;
            m_submittedUser.clear();
            m_submittedPassword.clear();
            if (keepPasswdCB != nullptr && keepPasswdCB->isChecked()
                && !submittedUser.trimmed().isEmpty() && !submittedPassword.isEmpty()) {
                m_configService.setCredentials(core::LoginCredentials::fromRawInput(
                    submittedUser, submittedPassword));
            }
        }
    }, Qt::QueuedConnection);
    // 入口被状态机拒绝时必须有回执——复位 busy 并提示，
    // 否则按钮永久停在"登录中…"，用户无从知道这次登录根本没发出去。
    connect(client, &ILoginService::smsRequestAccepted, this, &LoginDialog::startSmsCountdown,
            Qt::QueuedConnection);
    // 服务端确认后才启动 60s 倒计时；失败复位按钮并说明原因。
    connect(client, &ILoginService::smsSendFinished, this,
            [this](bool success, const QString &message) {
        if (success) {
            m_smsSendConfirmed = true;
            startSmsCountdown();
            if (!message.isEmpty()) {
                showFormError(remindLabel2, nullptr, message);
            }
        } else {
            m_smsSendConfirmed = false;
            resetSmsUi();
            showFormError(remindLabel2, idCardNumLe, message);
        }
    }, Qt::QueuedConnection);
    connect(client, &ILoginService::loginFlowRejected, this, [this](const QString &event) {
        setLoginBusy(false);
        // 短信请求被拒时按钮还在等待接受事实，必须显式放开；倒计时不启动。
        if (event == QStringLiteral("SmsRequested")) {
            m_smsSendConfirmed = false;
            smsPb->setText(tr("获取验证码"));
            smsPb->setEnabled(idCardNumLe->text().trimmed().length() == 4);
        }
        // event 是内部枚举名，不向用户拼写；文案说明当前阶段与可行动作。
        const QString reason = m_smsStage
            ? tr("当前处于短信验证阶段，请返回密码登录或选择扫码登录后再试")
            : tr("当前登录状态暂不接受该操作，请稍后重试");
        showFormError(remindLabel2, nullptr, reason);
        if (tabWidget->currentIndex() == 1) {
            tipsLabel->setTextFormat(Qt::PlainText);
            tipsLabel->setText(reason);
            m_qrCodeReady = false;
            if (qrRefreshPb != nullptr) {
                qrRefreshPb->show();
            }
        }
    }, Qt::QueuedConnection);
}
