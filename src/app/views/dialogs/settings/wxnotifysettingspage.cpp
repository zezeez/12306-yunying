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
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include "app/services/notificationservice.h"

namespace {

// M26：状态标签按动态属性 state（error/success/pending）着色并刷新样式。
void setWxTestStatus(QLabel *label, const QString &text, const char *state)
{
    if (label == nullptr) {
        return;
    }
    label->setProperty("state", state);
    label->setText(text);
    label->style()->unpolish(label);
    label->style()->polish(label);
}

const char *wxStatusState(const QString &status)
{
    if (status.contains(QStringLiteral("成功"))) {
        return "success";
    }
    static const char *kErrorWords[] = {
        "失败", "未启用", "未填写", "无法", "无效", "未知", "请先", "错误"
    };
    for (const char *word : kErrorWords) {
        if (status.contains(QString::fromUtf8(word))) {
            return "error";
        }
    }
    return "pending";
}

} // namespace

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
    linkla->setText(_("<a href=\"https://sct.ftqq.com/login\">点我获取 SendKey</a>"));
    linkla->setOpenExternalLinks(true);
    // M32：链接支持 Tab 聚焦与键盘激活，并给出自解释的无障碍名称。
    linkla->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard | Qt::TextBrowserInteraction);
    linkla->setFocusPolicy(Qt::TabFocus);
    linkla->setAccessibleName(tr("点我获取 SendKey，打开 Server 酱登录页"));
    msgla->setBuddy(linkla);
    QCheckBox *keepSendKeyCb = new QCheckBox(tr("记住SendKey"));
    QLineEdit *sendKeyLe = new QLineEdit;
    m_sendKeyLe = sendKeyLe;
    sendKeyLe->setEchoMode(QLineEdit::Password);
    sendKeyLe->setAccessibleName(tr("SendKey"));
    QPushButton *sendKeyToggle = new QPushButton(tr("显示"));
    sendKeyToggle->setObjectName(QStringLiteral("linkButton"));
    sendKeyToggle->setCheckable(true);
    sendKeyToggle->setToolTip(tr("显示或隐藏 SendKey"));
    sendKeyToggle->setAccessibleName(tr("显示或隐藏 SendKey"));
    sendKeyToggle->setMinimumWidth(44);
    connect(sendKeyToggle, &QPushButton::toggled, this, [sendKeyLe, sendKeyToggle](bool shown) {
        sendKeyLe->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        sendKeyToggle->setText(shown ? tr("隐藏") : tr("显示"));
    });
    // 编辑始终镜像到模型（本次发送立即生效），但只在"记住"勾选时落盘：
    // 秘密键每敲一个字符都 setValue 会在 macOS/Linux 每键拉起钥匙串子进程 +
    // 嵌套事件循环。改为编辑结束才写一次，是否落盘由 keepSendKey 门控。
    connect(sendKeyLe, &QLineEdit::editingFinished, this, [this, sendKeyLe] () {
        core::ConfigService &setting = m_settings;
        const QString text = sendKeyLe->text().trimmed();
        if (m_config->notifySetting.wxNotify.keepSendKey) {
            setting.setValue(core::kWxNotifySendKey, text);
        } else if (!text.isEmpty()) {
            // M26：未勾选“记住”时仍把当前 SendKey 同步进内存模型供本次测试使用，
            // 但 guard 期间不落盘；不能用 remove()，否则内存值也会被清空。
            core::ConfigService::ConfigWriteGuard guard;
            setting.setValue(core::kWxNotifySendKey, text);
        } else {
            setting.remove(core::kWxNotifySendKey);
        }
    });
    sendKeyLe->setPlaceholderText(tr("这里粘贴SendKey"));
    QLabel *la = new QLabel(tr("SendKey"));
    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addWidget(la);
    hlayout->addWidget(sendKeyLe);
    hlayout->addWidget(sendKeyToggle);
    hlayout->addStretch();

    connect(keepSendKeyCb, &QCheckBox::toggled, this, [this, sendKeyLe] (bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kWxNotifyKeepSendKey, checked);
        if (checked) {
            // 先输入后勾选：把当前编辑框文本立即落库，避免界面有码、模型为空。
            const QString text = sendKeyLe->text().trimmed();
            if (!text.isEmpty()) {
                setting.setValue(core::kWxNotifySendKey, text);
            }
        } else {
            // N67：取消"记住 SendKey"必须清空输入框并删除已落盘的明文键，
            // 否则仍用旧 key 发通知、明文继续留盘。
            {
                const QSignalBlocker blocker(sendKeyLe);
                sendKeyLe->clear();
            }
            setting.remove(core::kWxNotifySendKey);
        }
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
    wxNotifyLabel->setObjectName(QStringLiteral("notifyTestStatus"));
    wxNotifyLabel->setProperty("state", QStringLiteral("pending"));
    wxNotifyLabel->setWordWrap(true);
    wxNotifyLabel->setBuddy(sendKeyLe);
    QPushButton *testPb = new QPushButton(tr("测试"));
    m_testPb = testPb;
    m_testTimer = new QTimer(this);
    m_testTimer->setSingleShot(true);
    // M26：实际链路是 POST + 3s 等待 + GET，10s 过短；放宽到 20s。
    m_testTimer->setInterval(20 * 1000);
    connect(m_testTimer, &QTimer::timeout, this, [this]() {
        const bool enabled = m_enableCb != nullptr && m_enableCb->isChecked();
        if (m_testPb) {
            m_testPb->setEnabled(enabled);
            m_testPb->setText(tr("测试"));
        }
        // 超时不等于发送失败：给出“已提交未确认”的待定态而不是断言超时失败。
        setWxTestStatus(wxNotifyLabel, tr("已提交，未能确认送达状态"), "pending");
    });
    connect(testPb, &QPushButton::clicked, this, [this, sendKeyLe, enableCB] () {
        if (m_notifications == nullptr) {
            setWxTestStatus(wxNotifyLabel, tr("通知服务未就绪，无法发送测试消息"), "error");
            return;
        }
        const QString key = sendKeyLe->text().trimmed();
        if (key.isEmpty()) {
            setWxTestStatus(wxNotifyLabel, tr("请先填写 SendKey 再测试"), "error");
            sendKeyLe->setFocus();
            return;
        }
        {
            // 同步当前编辑框 SendKey 到内存模型（不强制落盘，尊重“记住”开关）。
            core::ConfigService::ConfigWriteGuard guard;
            m_settings.setValue(core::kWxNotifySendKey, key);
        }
        if (m_testPb) {
            m_testPb->setEnabled(false);
            m_testPb->setText(tr("发送中…"));
        }
        if (m_testTimer) {
            m_testTimer->start();
        }
        setWxTestStatus(wxNotifyLabel, tr("正在发送测试消息…"), "pending");
        QString msg = _("云映测试消息，收到此消息说明通知配置成功");
        m_notifications->sendWxNotify(msg);
    });
    m_enableCb = enableCB;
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
        // N03：回填是存量值，不是用户输入，屏蔽信号避免把旧值当新输入写回。
        const QSignalBlocker blocker(sendKeyLe);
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
    tab->addTab(widget, tr("微信通知设置"));
}

void WxNotifySettingsPage::commitPendingEdits()
{
    if (m_sendKeyLe != nullptr) {
        emit m_sendKeyLe->editingFinished();
    }
}

void WxNotifySettingsPage::wireServiceEvents()
{
    // 微信投递回执由服务发出，这里只把它显示到状态标签上。
    if (m_notifications == nullptr || wxNotifyLabel == nullptr) {
        return;
    }
    connect(m_notifications, &app::NotificationService::wxNotifyStatus, this,
            [this](const QString &status) {
                setWxTestStatus(wxNotifyLabel, status, wxStatusState(status));
                if (m_testTimer) {
                    m_testTimer->stop();
                }
                if (m_testPb) {
                    m_testPb->setEnabled(m_enableCb != nullptr && m_enableCb->isChecked());
                    m_testPb->setText(tr("测试"));
                }
            }, Qt::QueuedConnection);
}

} // namespace app
