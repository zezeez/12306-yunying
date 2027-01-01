#include "app/views/dialogs/settings/webhooknotifysettingspage.h"
#include "app/services/notificationservice.h"
#include "app/services/theme.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/config/config_keys.h"
#include "core/domain/literals.h"
#include "core/domain/notify_setting.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace {

// 状态标签按动态属性 state（error/success/pending）着色并刷新样式。
void setWebhookTestStatus(QLabel *label, const QString &text, const char *state)
{
    if (label == nullptr) {
        return;
    }
    label->setProperty("state", state);
    label->setText(text);
    app::theme::repolish(label);
}

const char *webhookStatusState(app::DeliveryState state)
{
    switch (state) {
    case app::DeliveryState::Success:
        return "success";
    case app::DeliveryState::Failure:
        return "error";
    case app::DeliveryState::Pending:
        return "pending";
    }
    return "pending";
}

} // namespace

namespace app {

WebhookNotifySettingsPage::WebhookNotifySettingsPage(core::ConfigService &settings,
                                                     const ConfigData *config,
                                                     app::NotificationService *notifications,
                                                     QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void WebhookNotifySettingsPage::build(QTabWidget *tab)
{
    core::ConfigService &setting = m_settings;
    const auto *webhook = m_config != nullptr ? &m_config->notifySetting.webhookNotify : nullptr;

    QCheckBox *enableCB = new QCheckBox(tr("启用 Webhook 通知"));
    enableCB->setObjectName(QStringLiteral("webhookEnableCheckBox"));
    m_enableCb = enableCB;

    QLabel *desc = new QLabel(
        tr("向下方地址发送 HTTP POST 请求（JSON）。支持通用 JSON、企业微信 / 钉钉群机器人"
           "与飞书机器人，地址通常包含访问令牌，请勿分享给他人。"));
    desc->setWordWrap(true);

    QLineEdit *urlLe = new QLineEdit;
    m_urlLe = urlLe;
    urlLe->setObjectName(QStringLiteral("webhookUrlEdit"));
    urlLe->setEchoMode(QLineEdit::Password);
    urlLe->setPlaceholderText(tr("https://example.com/webhook"));
    urlLe->setAccessibleName(tr("Webhook 地址"));

    QPushButton *urlToggle = new QPushButton(tr("显示"));
    urlToggle->setObjectName(QStringLiteral("linkButton"));
    urlToggle->setCheckable(true);
    urlToggle->setToolTip(tr("显示或隐藏 Webhook 地址"));
    urlToggle->setAccessibleName(tr("显示或隐藏 Webhook 地址"));
    urlToggle->setMinimumWidth(44);
    connect(urlToggle, &QPushButton::toggled, this, [urlLe, urlToggle](bool shown) {
        urlLe->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        urlToggle->setText(shown ? tr("隐藏") : tr("显示"));
    });

    // 与微信 SendKey 相同：地址是秘密键，编辑结束才写一次；未勾选“记住”时
    // 只同步内存模型供本次测试使用，不落盘。
    connect(urlLe, &QLineEdit::editingFinished, this, [this, urlLe]() {
        core::ConfigService &setting = m_settings;
        const QString text = urlLe->text().trimmed();
        if (m_config->notifySetting.webhookNotify.keepUrl) {
            setting.setValue(core::kWebhookNotifyUrl, text);
        } else if (!text.isEmpty()) {
            core::ConfigService::ConfigWriteGuard guard;
            setting.setValue(core::kWebhookNotifyUrl, text);
        } else {
            setting.remove(core::kWebhookNotifyUrl);
        }
    });

    QCheckBox *keepUrlCb = new QCheckBox(tr("记住 Webhook 地址"));
    keepUrlCb->setObjectName(QStringLiteral("webhookKeepUrlCheckBox"));
    connect(keepUrlCb, &QCheckBox::toggled, this, [this, urlLe](bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kWebhookNotifyKeepUrl, checked);
        if (checked) {
            // 先输入后勾选：把当前编辑框文本立即落库，避免界面有值、模型为空。
            const QString text = urlLe->text().trimmed();
            if (!text.isEmpty()) {
                setting.setValue(core::kWebhookNotifyUrl, text);
            }
        } else {
            // 取消“记住”必须清空输入框并删除已落盘的密文，避免明文残留。
            {
                const QSignalBlocker blocker(urlLe);
                urlLe->clear();
            }
            setting.remove(core::kWebhookNotifyUrl);
        }
    });

    QLabel *urlLabel = new QLabel(tr("Webhook 地址"));
    urlLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    urlLabel->setBuddy(urlLe);
    QWidget *urlField = new QWidget;
    QHBoxLayout *urlRow = new QHBoxLayout(urlField);
    urlRow->setContentsMargins(0, 0, 0, 0);
    urlRow->setSpacing(6);
    urlRow->addWidget(urlLe, 1);
    urlRow->addWidget(urlToggle);

    QComboBox *formatCombo = new QComboBox;
    formatCombo->setObjectName(QStringLiteral("webhookFormatCombo"));
    formatCombo->addItem(tr("通用 JSON"), QString::fromLatin1(WebhookFormat::kGeneric));
    formatCombo->addItem(tr("企业微信 / 钉钉"), QString::fromLatin1(WebhookFormat::kWeCom));
    formatCombo->addItem(tr("飞书"), QString::fromLatin1(WebhookFormat::kFeishu));
    formatCombo->setAccessibleName(tr("消息格式"));
    QLabel *formatLabel = new QLabel(tr("消息格式"));
    formatLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    formatLabel->setBuddy(formatCombo);
    connect(formatCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, formatCombo](int index) {
                if (index < 0) {
                    return;
                }
                core::ConfigService &setting = m_settings;
                setting.setValue(core::kWebhookNotifyFormat, formatCombo->itemData(index).toString());
            });

    QFormLayout *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    form->addRow(urlLabel, urlField);
    form->addRow(formatLabel, formatCombo);

    QVBoxLayout *vlayout = new QVBoxLayout;
    vlayout->addWidget(enableCB);
    vlayout->addWidget(desc);
    vlayout->addLayout(form);

    QHBoxLayout *keepRow = new QHBoxLayout;
    keepRow->addWidget(keepUrlCb);
    keepRow->addStretch();
    vlayout->addLayout(keepRow);

    m_statusLabel = new QLabel;
    m_statusLabel->setObjectName(QStringLiteral("notifyTestStatus"));
    m_statusLabel->setProperty("state", QStringLiteral("pending"));
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setBuddy(urlLe);
    vlayout->addWidget(m_statusLabel);

    QPushButton *testPb = new QPushButton(tr("测试"));
    testPb->setObjectName(QStringLiteral("webhookTestButton"));
    m_testPb = testPb;
    m_testTimer = new QTimer(this);
    m_testTimer->setSingleShot(true);
    m_testTimer->setInterval(20 * 1000);
    connect(m_testTimer, &QTimer::timeout, this, [this]() {
        if (m_testPb) {
            m_testPb->setEnabled(m_enableCb != nullptr && m_enableCb->isChecked());
            m_testPb->setText(tr("测试"));
        }
        // 超时只代表未收到回执，不能断言投递失败。
        setWebhookTestStatus(m_statusLabel, tr("已提交，未能确认送达状态"), "pending");
    });
    connect(testPb, &QPushButton::clicked, this, [this, urlLe]() {
        if (m_notifications == nullptr) {
            setWebhookTestStatus(m_statusLabel, tr("通知服务未就绪，无法发送测试消息"), "error");
            return;
        }
        const QString url = urlLe->text().trimmed();
        if (url.isEmpty()) {
            setWebhookTestStatus(m_statusLabel, tr("请先填写 Webhook 地址再测试"), "error");
            urlLe->setFocus();
            return;
        }
        if (!app::NotificationService::isValidWebhookUrl(url)) {
            setWebhookTestStatus(m_statusLabel,
                                 tr("Webhook 地址格式不正确，需以 http:// 或 https:// 开头"),
                                 "error");
            urlLe->setFocus();
            return;
        }
        {
            // 同步当前编辑框地址到内存模型（不强制落盘，尊重“记住”开关）。
            core::ConfigService::ConfigWriteGuard guard;
            m_settings.setValue(core::kWebhookNotifyUrl, url);
        }
        if (m_testPb) {
            m_testPb->setEnabled(false);
            m_testPb->setText(tr("发送中…"));
        }
        if (m_testTimer) {
            m_testTimer->start();
        }
        setWebhookTestStatus(m_statusLabel, tr("正在发送测试 Webhook…"), "pending");
        m_notifications->sendWebhook(_("云映测试消息，收到此消息说明通知配置成功"));
    });

    QHBoxLayout *testRow = new QHBoxLayout;
    testRow->addStretch();
    testRow->addWidget(testPb);
    vlayout->addLayout(testRow);
    vlayout->addStretch();

    QHBoxLayout *outhlayout = new QHBoxLayout;
    outhlayout->addLayout(vlayout);
    outhlayout->addStretch();

    // 初始化：只读已装载模型/配置，不在构建期把旧值写回。
    // 注意：ConfigService::setValue 走活模型 + 去抖落盘，磁盘 contains() 可能
    // 仍是 false；初始显示必须以活模型（ConfigData）为准，不能用 settings.value()。
    const bool keepUrl = webhook != nullptr
        ? webhook->keepUrl
        : setting.value(core::kWebhookNotifyKeepUrl, true).toBool();
    {
        const QSignalBlocker blocker(keepUrlCb);
        keepUrlCb->setChecked(keepUrl);
    }
    const QString url = webhook != nullptr
        ? webhook->url
        : setting.value(core::kWebhookNotifyUrl, QString()).toString();
    if (keepUrl) {
        const QSignalBlocker blocker(urlLe);
        urlLe->setText(url);
    }
    const QString format = webhook != nullptr
        ? webhook->format
        : setting.value(core::kWebhookNotifyFormat,
                        QString::fromLatin1(WebhookFormat::kGeneric)).toString();
    {
        const QSignalBlocker blocker(formatCombo);
        const int formatIndex = formatCombo->findData(format);
        formatCombo->setCurrentIndex(formatIndex >= 0 ? formatIndex : 0);
    }
    const bool enabled = webhook != nullptr
        ? webhook->enable
        : setting.value(core::kWebhookNotifyEnable, false).toBool();
    {
        const QSignalBlocker blocker(enableCB);
        enableCB->setChecked(enabled);
    }
    const auto applyEnabled = [this, urlLe, urlToggle, keepUrlCb, formatCombo, enableCB]() {
        const bool on = enableCB->isChecked();
        urlLe->setEnabled(on);
        urlToggle->setEnabled(on);
        keepUrlCb->setEnabled(on);
        formatCombo->setEnabled(on);
        if (m_testPb) {
            const bool busy = m_testTimer != nullptr && m_testTimer->isActive();
            m_testPb->setEnabled(on && !busy);
        }
    };
    connect(enableCB, &QCheckBox::toggled, this, [this, applyEnabled](bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kWebhookNotifyEnable, checked);
        applyEnabled();
    });
    applyEnabled();

    QWidget *widget = new QWidget;
    widget->setLayout(outhlayout);
    tab->addTab(widget, tr("Webhook 通知设置"));
}

void WebhookNotifySettingsPage::commitPendingEdits()
{
    if (m_urlLe != nullptr) {
        emit m_urlLe->editingFinished();
    }
}

void WebhookNotifySettingsPage::wireServiceEvents()
{
    if (m_notifications == nullptr || m_statusLabel == nullptr) {
        return;
    }
    connect(m_notifications, &app::NotificationService::webhookResult, this,
            [this](app::DeliveryState state, const QString &status) {
                setWebhookTestStatus(m_statusLabel, status, webhookStatusState(state));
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
