#include "app/ui/dialog/logindialog.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"
#include "core/domain/literals.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "app/ui/widget/completeedit.h"
#include "net/networkexecutor.h"
#include "net/netevents.h"
#include "net/iloginservice.h"
#include "net/iloginservice.h"
#include "net/netevents.h"
#include "12306.h"
#include <QWidget>
#include <QTabWidget>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QMessageBox>
#include <QPixmap>
#include <QCheckBox>
#include <QRect>
#include <QMovie>
#include <QHostInfo>
#include <QComboBox>
#include "version.h"

LoginDialog::LoginDialog(net::NetworkExecutor *executor, NetEvents *events, ILoginService *login, ConfigData *config, QWidget *parent) :
    QDialog(parent),
    m_executor(executor), m_events(events), m_login(login),
    m_config(config)
{
    setWindowIcon(QIcon(_(":/icon/images/ticket.ico")));
}

LoginDialog::~LoginDialog()
{
}

void LoginDialog::setUp()
{
    tabWidget = new QTabWidget;
    core::ConfigStore setting;

    QPixmap pixmap;
    pixmap.load(QStringLiteral(":/icon/images/yy.png"));
    logoLabel = new QLabel;
    logoLabel->setPixmap(pixmap);
    logoLabel->setAlignment(Qt::AlignCenter);

    userNameLa = new QLabel(tr("账号: "));
    userNameLe = new QLineEdit;
    passwdLa = new QLabel(tr("密码: "));
    passwdLe = new QLineEdit;
    passwdLe->setEchoMode(QLineEdit::Password);

    QFont font;
    remindLabel1 = new QLabel;
    remindLabel1->setStyleSheet(_("color: red"));
    font.setPointSize(10);
    remindLabel1->setFont(font);
    remindLabel1->setMargin(0);
    remindLabel1->setFixedSize(200, 20);

    QFormLayout *fLayout = new QFormLayout;
    fLayout->addRow(logoLabel);
    fLayout->addRow(userNameLa, userNameLe);
    fLayout->addRow(passwdLa, passwdLe);
    fLayout->addRow(remindLabel1);
    fLayout->setFormAlignment(Qt::AlignHCenter);
    fLayout->setSpacing(15);

    //ConfigData *configData = m_config;
    userNameLe->setPlaceholderText(tr("12306用户名/邮箱/手机号"));
    userNameLe->setFocus();
    //userNameLe->setText(loginInfo.account);
    passwdLe->setPlaceholderText(tr("密码"));
    //passwdLe->setText(loginInfo.passwd);
    keepPasswdCB = new QCheckBox;
    keepPasswdCB->setText(tr("记住密码"));

    QVBoxLayout *vLayout = new QVBoxLayout;
    //fLayout->addWidget(logoLabel);
    vLayout->addLayout(fLayout);
    QHBoxLayout *hLayout = new QHBoxLayout;
    hLayout->addWidget(keepPasswdCB);
    hLayout->setAlignment(Qt::AlignCenter);
    vLayout->addLayout(hLayout);

    //vLayout->addWidget(label);
    //vLayout->setMargin(20);

    hLayout = new QHBoxLayout;
    smsLe = new QLineEdit;
    idCardNumLe = new QLineEdit;
    connect(idCardNumLe, &QLineEdit::textChanged, this, &LoginDialog::idCardNumLeTextChanged);
    idCardNumLe->hide();
    smsPb = new QPushButton;
    smsPb->setText(tr("获取验证码"));
    connect(smsPb, &QPushButton::clicked, this, &LoginDialog::smsRefreshLimit);
    smsPb->hide();
    smsLe->hide();
    smsPb->setMinimumHeight(20);
    smsLe->setMinimumHeight(20);
    idCardNumLe->setMinimumHeight(20);
    hLayout->addWidget(smsLe);
    hLayout->addWidget(smsPb);
    //vLayout->addSpacing(20);
    vLayout->addWidget(idCardNumLe);
    //vLayout->addSpacing(10);
    vLayout->addLayout(hLayout);
    remindLabel2 = new QLabel;
    remindLabel2->setStyleSheet(_("color: red"));
    font.setPointSize(10);
    remindLabel2->setFont(font);
    remindLabel2->setFixedSize(200, 20);
    vLayout->addWidget(remindLabel2);
    vLayout->addStretch();

    loginPb = new QPushButton;
    //button->setText(tr("刷新"));
    //connect(button, &QPushButton::clicked, this, &MainWindow::refreshVarificationImage);
    //hLayout->addWidget(button);
    //hLayout->addStretch();

    //button = new QPushButton;
    loginPb->setText(tr("登陆"));
    connect(loginPb, &QPushButton::clicked, this, &LoginDialog::onLogin);
    hLayout = new QHBoxLayout;
    hLayout->addStretch();
    hLayout->addWidget(loginPb);
    hLayout->addStretch();

    bool checked = setting.value(core::kLoginKeepPasswd, false).value<bool>();
    if (checked) {
        QString text = setting.value(core::kLoginUsername, _("")).value<QString>();
        userNameLe->setText(text);
        text = setting.value(core::kLoginPasswd, _("")).value<QString>();
        if (!text.isEmpty()) {
            // value() 在持久化层已经解码：拿到的就是明文，直接回填控件。
            // 旧格式（纯 SM4）的兼容与升级也由那一层统一处理，这里不再解密。
            passwdLe->setText(text);
        }
        loginPb->setFocus();
    }
    keepPasswdCB->setChecked(checked);
    connect(keepPasswdCB, &QCheckBox::toggled, this, [] (bool checked) {
        core::ConfigStore setting;
        setting.setValue(core::kLoginKeepPasswd, checked);
        if (!checked) {
            // 取消勾选必须真的把已落盘的密文删掉：旧实现只改布尔值，
            // 密码一直躺在 QSettings 里，用户以为"不再记住"了。
            setting.remove(core::kLoginPasswd);
            setting.remove(core::kLoginUsername);
        }
    });

    vLayout->addLayout(hLayout);
    vLayout->setAlignment(Qt::AlignHCenter);

    //nHelper->getVarificationImage();

    QWidget *widget = new QWidget;
    widget->setLayout(vLayout);
    tabWidget->addTab(widget, tr("密码登陆"));

    qrCodeLabel = new ClickLabel;
    tipsLabel = new QLabel;
    qrCodeLabel->setAlignment(Qt::AlignCenter);
    tipsLabel->setAlignment(Qt::AlignCenter);
    vLayout = new QVBoxLayout;
    vLayout->addWidget(qrCodeLabel);
    vLayout->addWidget(tipsLabel);
    vLayout->setAlignment(Qt::AlignCenter);
    qrCodeWidget = new QWidget;
    qrCodeWidget->setLayout(vLayout);
    tabWidget->addTab(qrCodeWidget, tr("扫码登陆"));

    hLayout = new QHBoxLayout;
    hLayout->addWidget(tabWidget);
    setLayout(hLayout);
    resize(QSize(300, 300));
    connect(tabWidget, &QTabWidget::currentChanged, this, &LoginDialog::tabIndexChanged);
    connect(qrCodeLabel, &ClickLabel::clicked, this, &LoginDialog::qrCodeLabelClicked);

    qrCodeRefreshTimer = nullptr;
    //show();

    setWindowTitle(tr("云映 ") + tr(THISVERSION));
}

void LoginDialog::tabIndexChanged(int index)
{
    QPixmap pixmap = qrCodeLabel->pixmap();

    if (index == 1 && pixmap.isNull()) {
        m_executor->post([login = m_login]() { login->createQrCode(); });
    }
}

void LoginDialog::qrCodeLabelClicked()
{
    m_executor->post([login = m_login]() { login->createQrCode(); });
}

void LoginDialog::selectQrCodeTab()
{
    tabWidget->setCurrentIndex(1);
    if (qrCodeRefreshTimer) {
        qrCodeRefreshTimer->start();
    }
}

void LoginDialog::hideQrCodeTab()
{
    if (tabWidget->count() == 2) {
        tabWidget->setCurrentIndex(0);
        tabWidget->removeTab(1);
        if (qrCodeRefreshTimer) {
            qrCodeRefreshTimer->stop();
            delete qrCodeRefreshTimer;
            qrCodeRefreshTimer = nullptr;
        }
    }
}

void LoginDialog::showQrCodeTab()
{
    if (tabWidget->count() == 1) {
        tabWidget->addTab(qrCodeWidget, tr("扫码登陆"));
        tabWidget->setCurrentIndex(1);
    }
}

void LoginDialog::selectPasswordTab()
{
    tabWidget->setCurrentIndex(0);
    if (qrCodeRefreshTimer) {
        qrCodeRefreshTimer->stop();
    }
}

void LoginDialog::smsRefreshLimit()
{
    smsPb->setDisabled(true);
    // 每次点击重建一份倒计时：先回收上一轮，避免多个 timer 并发改写按钮文案；
    // 计数改为成员，彻底去掉函数内 static（那会让所有对话框实例共享同一倒计时）。
    if (smsCountdownTimer) {
        smsCountdownTimer->stop();
        smsCountdownTimer->deleteLater();
        smsCountdownTimer = nullptr;
    }
    smsCountdown = 60;
    // 挂到对话框父树：销毁时自动回收，不再只靠"倒计时走完"这一条路径释放。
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
            smsPb->setText(QString::number(smsCountdown));
        }
    });
    smsPb->setText(QStringLiteral("60"));
    smsCountdownTimer->start();
    smsLe->setFocus();
    const QString smsIdCard = idCardNumLe->text().trimmed();
    m_executor->post([login = m_login, smsIdCard]() { login->sendSmsRequest(smsIdCard); });
}

void LoginDialog::idCardNumLeTextChanged(const QString &text)
{
    if (text.length() == 4 && smsPb->text() == QStringLiteral("获取验证码")) {
        smsPb->setEnabled(true);
    } else {
        smsPb->setDisabled(true);
    }
}

void LoginDialog::showSmsVerification()
{
    QWidget *widget = tabWidget->widget(0);
    QVBoxLayout *vLayout = static_cast<QVBoxLayout *>(widget->layout());

    loginPb->setText(tr("提交"));
    disconnect(loginPb, &QPushButton::clicked, nullptr, nullptr);
    connect(loginPb, &QPushButton::clicked, this, &LoginDialog::onSmsVerificationLogin);
    idCardNumLe->setPlaceholderText(tr("请输入登陆账号绑定的证件号后4位"));
    smsLe->setPlaceholderText(tr("短信验证码"));

    idCardNumLe->show();
    idCardNumLe->setFocus();
    smsLe->show();
    smsPb->setDisabled(true);
    smsPb->show();
    selectPasswordTab();
    vLayout->setAlignment(Qt::AlignHCenter);
}

void LoginDialog::hideSmsVerification()
{
    loginPb->setText(tr("登陆"));
    disconnect(loginPb, &QPushButton::clicked, nullptr, nullptr);
    connect(loginPb, &QPushButton::clicked, this, &LoginDialog::onLogin);
    idCardNumLe->hide();
    smsLe->hide();
    smsPb->hide();
    selectPasswordTab();
}

void LoginDialog::hideUserNamePasswd()
{
    //logoLabel->hide();

    userNameLa->hide();
    userNameLe->hide();
    passwdLa->hide();
    passwdLe->hide();

    remindLabel1->hide();
    keepPasswdCB->hide();
}

void LoginDialog::showUserNamePasswd()
{
    //logoLabel->show();

    userNameLa->show();
    userNameLe->show();
    passwdLa->show();
    passwdLe->show();

    remindLabel1->show();
    keepPasswdCB->show();
}

void LoginDialog::onLogin()
{
    if (verifyInput() == false)
        return;

    QString userName = userNameLe->text().trimmed();
    QString passwd = passwdLe->text().trimmed();
    core::ConfigStore setting;
    bool checked = keepPasswdCB->isChecked();
    if (checked) {
        setting.setValue(core::kLoginUsername, userName);
        if (!passwd.isEmpty()) {
            // 加密由 ConfigStore 负责（它按绑定表判断哪些键是秘密字段），
            // 这里传明文，避免"界面加密一次、持久化层再加密一次"。
            setting.setValue(core::kLoginPasswd, passwd);
        }
    } else {
        setting.remove(core::kLoginPasswd);
        setting.remove(core::kLoginUsername);
    }
    m_executor->post([login = m_login]() { login->onLogin(); });
}

void LoginDialog::onSmsVerificationLogin()
{
    if (idCardNumLe->text().trimmed().length() != 4) {
        remindLabel2->setText(tr("请输入正确的登陆账号绑定的证件号后4位"));
        return;
    }
    QString verification_code = smsLe->text().trimmed();
    if (verification_code.isEmpty()) {
        remindLabel2->setText(tr("请输入验证码"));
        return;
    }
    if (verification_code.length() != 6) {
        remindLabel2->setText(tr("请输入正确的验证码"));
        return;
    }
    remindLabel2->setText(tr(""));
    const QString smsCode = verification_code;
    m_executor->post([login = m_login, smsCode]() { login->onSmsVerificationLogin(smsCode); });
}

bool LoginDialog::verifyInput()
{
    QString userName = userNameLe->text().trimmed();
    QString passwd = passwdLe->text().trimmed();
    if (userName.isEmpty()) {
        remindLabel1->setText(tr("请输入用户名！"));
        return false;
    }
    if (passwd.isEmpty()) {
        remindLabel1->setText(tr("请输入密码！"));
        return false;
    }
    if (passwd.length() < 6) {
        remindLabel1->setText(tr("密码长度不能少于6位！"));
        return false;
    }
    remindLabel1->setText(tr(""));
    ConfigData *configData = m_config;
    configData->setUserLoginName(userName);
    configData->setUserLoginPaswd(passwd);
    return true;
}

void LoginDialog::reset()
{
    if (tabWidget->currentIndex() == 0) {
        hideSmsVerification();
        showUserNamePasswd();
    } else {
        m_executor->post([login = m_login]() { login->createQrCode(); });
    }
}

void LoginDialog::qrCodeRefreshTimeout()
{
    const QString uuid = qrCodeUuid;
    m_executor->post([login = m_login, uuid]() { login->checkQrCode(uuid); });
}

void LoginDialog::showLoadingQrCode()
{
    QWidget *widget = tabWidget->widget(1);
    QVBoxLayout *vLayout = static_cast<QVBoxLayout *>(widget->layout());
    QLabel *label = static_cast<QLabel *>(vLayout->itemAt(0)->widget());
    QLabel *tipsLabel = static_cast<QLabel *>(vLayout->itemAt(1)->widget());
    QMovie *movie = label->movie();
    if (!movie) {
        movie = new QMovie(_(":/icon/images/loading.gif"));
        label->setMovie(movie);
        movie->start();
    } else {
        movie->stop();
        movie->start();
    }
    tipsLabel->setText(QStringLiteral("加载中..."));
}

void LoginDialog::showLoadedQrCode(const QVariantMap &varMap)
{
    QWidget *widget = tabWidget->widget(1);
    QVBoxLayout *vLayout = static_cast<QVBoxLayout *>(widget->layout());
    ClickLabel *label = static_cast<ClickLabel *>(vLayout->itemAt(0)->widget());
    QLabel *tipsLabel = static_cast<QLabel *>(vLayout->itemAt(1)->widget());
    QMovie *movie = label->movie();
    if (movie) {
        label->setMovie(nullptr);
        movie->stop();
        delete movie;
    }
    QPixmap pixMap;
    QByteArray base64Data = varMap[_("image")].toByteArray();
    QByteArray image = QByteArray::fromBase64(base64Data);
    pixMap.loadFromData(image);
    label->setPixmap(pixMap);
    tipsLabel->setText(tr("打开12306手机APP扫描二维码"));
    qrCodeUuid = varMap[_("uuid")].toString();
    if (!qrCodeRefreshTimer) {
        qrCodeRefreshTimer = new QTimer(this);
        connect(qrCodeRefreshTimer, &QTimer::timeout, this, &LoginDialog::qrCodeRefreshTimeout);
        qrCodeRefreshTimer->setInterval(1000);
    }

    qrCodeRefreshTimer->start();
}

void LoginDialog::updateQrCodeStatus(int status)
{
    QPixmap pixMap;

    // 0：未识别、
    // 1：已识别，暂未授权（未点击授权或不授权）、
    // 2：登录成功，（已识别且已授权）、
    // 3：已失效、
    // 5系统异常
    switch (status) {
    case 0:
        break;
    case 1:
        pixMap.load(QStringLiteral(":/icon/images/login-success.png"));
        qrCodeLabel->setPixmap(pixMap);
        tipsLabel->setText(tr("已扫码，请在12306 APP上点击确认"));
        break;
    case 2: {
        m_executor->post([login = m_login]() {
            login->loginIndex();
            login->passportUamtk();
        });
        qrCodeRefreshTimer->stop();
        break;
    }
    case 3:
        pixMap.load(QStringLiteral(":/icon/images/qrcode_invalid.png"));
        qrCodeLabel->setPixmap(pixMap);
        tipsLabel->setText(tr("二维码已失效，点击刷新"));
        qrCodeRefreshTimer->stop();
        break;
    case 5:
        pixMap.load(QStringLiteral(":/icon/images/qrcode_invalid.png"));
        qrCodeLabel->setPixmap(pixMap);
        tipsLabel->setText(tr("系统错误，点击刷新"));
        qrCodeRefreshTimer->stop();
        break;
    default:
        pixMap.load(QStringLiteral(":/icon/images/qrcode_invalid.png"));
        qrCodeLabel->setPixmap(pixMap);
        tipsLabel->setText(tr("二维码已失效，点击刷新"));
        qrCodeRefreshTimer->stop();
        break;
    }
}



// 登录流程与界面之间的信号在这里接线：以前散在主窗口里，主窗口因此需要知道
// 二维码/短信/账号密码三种登录方式各自的控件。
void LoginDialog::wireNetEvents()
{
    ILoginService *client = m_login;
    connect(client, &ILoginService::hideQrCodeTabRequested, this, &LoginDialog::hideQrCodeTab, Qt::QueuedConnection);
    connect(client, &ILoginService::showQrCodeTabRequested, this, &LoginDialog::showQrCodeTab, Qt::QueuedConnection);
    connect(client, &ILoginService::showSmsVerificationRequested, this, &LoginDialog::showSmsVerification, Qt::QueuedConnection);
    connect(client, &ILoginService::hideSmsVerificationRequested, this, &LoginDialog::hideSmsVerification, Qt::QueuedConnection);
    connect(client, &ILoginService::hideUserNamePasswordRequested, this, &LoginDialog::hideUserNamePasswd, Qt::QueuedConnection);
    connect(client, &ILoginService::showUserNamePasswordRequested, this, &LoginDialog::showUserNamePasswd, Qt::QueuedConnection);
    connect(client, &ILoginService::showLoadingQrCodeRequested, this, &LoginDialog::showLoadingQrCode, Qt::QueuedConnection);
    connect(client, &ILoginService::loadedQrCodeReceived, this, &LoginDialog::showLoadedQrCode, Qt::QueuedConnection);
    connect(client, &ILoginService::qrCodeStatusChanged, this, &LoginDialog::updateQrCodeStatus, Qt::QueuedConnection);
    connect(client, &ILoginService::loginReminderChanged, this, [this](const QString &message) {
        remindLabel2->setText(message);
    }, Qt::QueuedConnection);
    connect(m_events, &NetEvents::messageBoxRequested, this,
            [this](int type, const QString &title, const QString &message) {
        if (type == WarningMessage) {
            QMessageBox::warning(this, title, message, QMessageBox::Ok);
        } else if (type == InformationMessage) {
            QMessageBox::information(this, title, message, QMessageBox::Ok);
        }
    }, Qt::QueuedConnection);
}
