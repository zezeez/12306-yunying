#include "app/views/dialogs/settings/cdnsettingspage.h"

#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace app {

CdnSettingsPage::CdnSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                 app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void CdnSettingsPage::build(QTabWidget *tab)
{
    const core::ConfigService::ConfigWriteGuard writeGuard;

    m_enableCb = new QCheckBox(tr("启用 CDN 节点调度"));
    m_enableCb->setToolTip(tr("仅对 kyfw.12306.cn 生效；URL、Host、SNI 与证书校验保持不变"));

    m_portSb = new QSpinBox;
    m_portSb->setRange(1, 65535);
    m_portSb->setToolTip(tr("本地代理监听端口，仅绑定 127.0.0.1"));

    QHBoxLayout *portRow = new QHBoxLayout;
    portRow->addWidget(new QLabel(tr("代理端口")));
    portRow->addWidget(m_portSb);
    portRow->addStretch();

    m_ipEdit = new QPlainTextEdit;
    m_ipEdit->setPlaceholderText(tr("每行一个 IP，例如：\n1.2.3.4\n2001:db8::1"));
    m_ipEdit->setMinimumHeight(150);
    m_ipEdit->setToolTip(tr("留空表示不使用节点；# 开头的行会被忽略"));

    QPushButton *testPb = new QPushButton(tr("测试节点"));
    testPb->setToolTip(tr("只测试不启用：按 kyfw.12306.cn 校验证书，3 秒超时"));

    QPushButton *applyPb = new QPushButton(tr("应用节点"));
    applyPb->setToolTip(tr("先测试节点可用性（按 kyfw.12306.cn 校验证书，3 秒超时），"
                           "测试完成后用可用节点重启本地代理"));

    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("settingsHint"));
    m_testResult = new QLabel;
    m_testResult->setObjectName(QStringLiteral("settingsHint"));
    m_testResult->setWordWrap(true);

    QLabel *hint = new QLabel(tr("启用后 kyfw.12306.cn 的请求经本地 CONNECT 代理转发；"
                                 "代理只决定连接哪个 IP，不解密 TLS，也不改 Cookie 域。"
                                 "关闭时自动停止代理子进程并恢复直连。"));
    hint->setWordWrap(true);
    hint->setObjectName(QStringLiteral("settingsHint"));

    connect(m_enableCb, &QCheckBox::toggled, this, [this](bool checked) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCdnProxyEnabled, checked);
        refreshControlsEnabled();
        refreshSummary();
        emit cdnConfigChanged();
        // 从关到开：触发一次 DNS 地址解析，把节点补进编辑框。
        // 初始化时 QSignalBlocker 已挡住 toggled，不会在构建期误触发。
        if (checked) {
            emit cdnEnabledFromOff();
        }
    });
    connect(m_portSb, qOverload<int>(&QSpinBox::valueChanged), this, [this](int port) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCdnProxyPort, port);
        emit cdnConfigChanged();
    });
    connect(m_ipEdit, &QPlainTextEdit::textChanged, this, [this]() {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCdnProxyIpList, m_ipEdit->toPlainText());
        refreshSummary();
    });
    connect(testPb, &QPushButton::clicked, this, [this]() {
        const QString text = m_ipEdit->toPlainText();
        m_settings.setValue(core::kCdnProxyIpList, text);
        const QStringList lines = text.split(QLatin1Char('\n'));
        int count = 0;
        for (const QString &line : lines) {
            const QString trimmed = line.trimmed();
            if (!trimmed.isEmpty() && !trimmed.startsWith(QLatin1Char('#'))) {
                ++count;
            }
        }
        m_testResult->setText(tr("正在测试 %1 个节点…").arg(count));
        emit cdnTestRequested(text);
    });
    connect(applyPb, &QPushButton::clicked, this, [this]() {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCdnProxyIpList, m_ipEdit->toPlainText());
        emit cdnConfigChanged();
    });

    core::ConfigService &setting = m_settings;
    {
        const QSignalBlocker enableBlock(m_enableCb);
        const QSignalBlocker portBlock(m_portSb);
        const QSignalBlocker ipBlock(m_ipEdit);
        m_enableCb->setChecked(setting.value(core::kCdnProxyEnabled, false).toBool());
        m_portSb->setValue(setting.value(core::kCdnProxyPort, 8899).toInt());
        m_ipEdit->setPlainText(setting.value(core::kCdnProxyIpList, QString()).toString());
    }
    refreshControlsEnabled();
    refreshSummary();

    QVBoxLayout *layout = new QVBoxLayout;
    layout->addWidget(hint);
    layout->addWidget(m_enableCb);
    layout->addLayout(portRow);
    layout->addWidget(new QLabel(tr("CDN 节点 IP（每行一个）")));
    layout->addWidget(m_ipEdit);
    layout->addWidget(m_summary);
    layout->addWidget(m_testResult);
    QHBoxLayout *buttonRow = new QHBoxLayout;
    buttonRow->addStretch();
    buttonRow->addWidget(testPb);
    buttonRow->addWidget(applyPb);
    layout->addLayout(buttonRow);
    layout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(layout);
    tab->addTab(widget, tr("CDN设置"));
}

void CdnSettingsPage::showTestResult(const QStringList &available, const QStringList &rejected)
{
    if (m_testResult == nullptr) {
        return;
    }
    const int total = available.size() + rejected.size();
    if (total == 0) {
        m_testResult->setText(tr("测试完成：没有可测试的 IP（检查格式是否为每行一个）。"));
        return;
    }
    const auto brief = [](const QStringList &items) {
        const QString head = QStringList(items.mid(0, 5)).join(QLatin1String(", "));
        return items.size() > 5 ? tr("%1 等 %2 个").arg(head).arg(items.size()) : head;
    };
    if (available.isEmpty()) {
        m_testResult->setText(tr("测试完成：0/%1 可用，节点均不可用：%2")
                                  .arg(total).arg(brief(rejected)));
        return;
    }
    m_testResult->setText(tr("测试完成：%1/%2 可用：%3")
                              .arg(available.size()).arg(total).arg(brief(available)));
}

void CdnSettingsPage::appendDnsAddresses(const QStringList &addresses)
{
    if (m_ipEdit == nullptr || addresses.isEmpty()) {
        return;
    }
    // 解析已有行（保留注释与空行），按「去掉行内注释后的裸地址」去重，
    // 新解析结果追加到末尾。只改编辑框：其 textChanged 会同步写 kCdnProxyIpList，
    // 不触发 cdnConfigChanged，因此不会重启代理。
    QStringList lines = m_ipEdit->toPlainText().split(QLatin1Char('\n'));
    QSet<QString> seen;
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty() && !trimmed.startsWith(QLatin1Char('#'))) {
            seen.insert(trimmed);
        }
    }
    int added = 0;
    for (const QString &address : addresses) {
        const QString trimmed = address.trimmed();
        if (trimmed.isEmpty() || seen.contains(trimmed)) {
            continue;
        }
        seen.insert(trimmed);
        lines.append(trimmed);
        ++added;
    }
    if (added == 0) {
        return;
    }
    const QSignalBlocker ipBlock(m_ipEdit);
    m_ipEdit->setPlainText(lines.join(QLatin1Char('\n')));
    // QSignalBlocker 期间 textChanged 不触发，这里显式写一次配置。
    m_settings.setValue(core::kCdnProxyIpList, m_ipEdit->toPlainText());
    refreshSummary();
    if (m_testResult != nullptr) {
        m_testResult->setText(tr("DNS 解析完成：新增 %1 个节点（点击“应用节点”生效）。")
                                  .arg(added));
    }
}

void CdnSettingsPage::refreshControlsEnabled()
{
    const bool enabled = m_enableCb != nullptr && m_enableCb->isChecked();
    if (m_portSb != nullptr) {
        m_portSb->setEnabled(enabled);
    }
    if (m_ipEdit != nullptr) {
        m_ipEdit->setEnabled(enabled);
    }
}

void CdnSettingsPage::refreshSummary()
{
    if (m_ipEdit == nullptr || m_summary == nullptr) {
        return;
    }
    int count = 0;
    const QStringList lines = m_ipEdit->toPlainText().split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty() && !trimmed.startsWith(QLatin1Char('#'))) {
            ++count;
        }
    }
    m_summary->setText(tr("已填写 %1 个节点；点击“应用节点”后会先做 TLS 可用性测试"
                          "（3 秒超时），只有可用节点交给代理。").arg(count));
}

} // namespace app
