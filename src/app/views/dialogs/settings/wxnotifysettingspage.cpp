#include "app/views/dialogs/settings/wxnotifysettingspage.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include <QCheckBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <QLineEdit>
#include <QPushButton>
#include "app/services/notificationservice.h"


namespace app {

WxNotifySettingsPage::WxNotifySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                            app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void WxNotifySettingsPage::build(QTabWidget *tab)
{
    QCheckBox *enableCB = new QCheckBox(tr("启用"));
    QLabel *msgla = new QLabel;

    msgla->setText(tr("调用server酱消息接口，可发企业微信应用、手机\n"
                      "客户端、群机器人、微信服务号消息，请点击下方链\n"
                      "接扫码关注获得SendKey，并将SendKey填入下方的\n"
                      "输入框中。如失效请重新获取SendKey"));
    QLabel *linkla = new QLabel;
    linkla->setText(_("<a href=\"https://sct.ftqq.com/login\">点我</a>"));
    linkla->setOpenExternalLinks(true);
    QCheckBox *keepSendKeyCb = new QCheckBox(tr("记住SendKey"));
    QLineEdit *sendKeyLe = new QLineEdit;
    connect(sendKeyLe, &QLineEdit::textChanged, this, [this, sendKeyLe] () {
        if (m_config->notifySetting.wxNotify.keepSendKey) {
            core::ConfigService &setting = m_settings;
            setting.setValue(core::kWxNotifySendKey, sendKeyLe->text().trimmed());
        }
    });
    sendKeyLe->setPlaceholderText(tr("这里粘贴SendKey"));
    QLabel *la = new QLabel(tr("SendKey"));
    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addWidget(la);
    hlayout->addWidget(sendKeyLe);
    hlayout->addStretch();

    connect(keepSendKeyCb, &QCheckBox::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kWxNotifyKeepSendKey, checked);
    });
    QHBoxLayout *outhlayout = new QHBoxLayout;
    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(enableCB);
    vlayout->addWidget(msgla);
    vlayout->addWidget(linkla);
    vlayout->addLayout(hlayout);

    hlayout = new QHBoxLayout;
    hlayout->addWidget(keepSendKeyCb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    wxNotifyLabel = new QLabel;
    wxNotifyLabel->setStyleSheet(_("color: red"));
    QPushButton *testPb = new QPushButton(tr("测试"));
    connect(testPb, &QPushButton::clicked, this, [this] () {
        QString msg = _("云映测试消息，收到此消息说明通知配置成功");
        m_notifications->sendWxNotify(msg);
        wxNotifyLabel->clear();
    });
    connect(enableCB, &QCheckBox::toggled, this, [=] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kWxNotifyEnable, checked);
        sendKeyLe->setEnabled(checked);
        keepSendKeyCb->setEnabled(checked);
        testPb->setEnabled(checked);
    });
    core::ConfigService &setting = m_settings;
    bool checked = setting.value(core::kWxNotifyKeepSendKey, true).value<bool>();
    keepSendKeyCb->setChecked(checked);
    if (checked) {
        QString text = setting.value(core::kWxNotifySendKey, QString()).value<QString>();
        sendKeyLe->setText(text);
    }
    checked = setting.value(core::kWxNotifyEnable, false).value<bool>();
    enableCB->setChecked(checked);
    keepSendKeyCb->setEnabled(checked);
    sendKeyLe->setEnabled(checked);
    testPb->setEnabled(checked);

    vlayout->addWidget(wxNotifyLabel);

    hlayout = new QHBoxLayout;
    hlayout->addStretch();
    hlayout->addWidget(testPb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    vlayout->addStretch();
    outhlayout->addLayout(vlayout);
    outhlayout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(outhlayout);
    tab->addTab(widget, tr("微信通知"));
}

void WxNotifySettingsPage::wireServiceEvents()
{
    // 微信投递回执由服务发出，这里只把它显示到状态标签上。
    if (m_notifications == nullptr || wxNotifyLabel == nullptr) {
        return;
    }
    connect(m_notifications, &app::NotificationService::wxNotifyStatus,
            wxNotifyLabel, &QLabel::setText, Qt::QueuedConnection);
}

} // namespace app
