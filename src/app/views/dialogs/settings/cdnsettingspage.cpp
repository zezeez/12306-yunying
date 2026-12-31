#include "app/views/dialogs/settings/cdnsettingspage.h"
#include "app/services/layout_metrics.h"
#include "app/services/theme.h"

#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "net/contracts/cdn_dns_regions.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QTimer>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace {

// I87：测试/摘要/启用拒绝原因按 state 语义着色，不靠同一行灰字区分成败。
void setCdnStatus(QLabel *label, const QString &text, const char *state)
{
    if (label == nullptr) {
        return;
    }
    label->setProperty("state", state);
    label->setText(text);
    if (label->style() != nullptr) {
        app::theme::repolish(label);
    }
}

} // namespace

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
    m_portSb->setKeyboardTracking(false); // #6/#9：逐键提交会写配置并重建代理
    m_portSb->setRange(1, 65535);
    m_portSb->setToolTip(tr("本地代理监听端口，仅绑定 127.0.0.1"));

    m_portSb->setAccessibleName(tr("代理端口"));

    m_modeCombo = new QComboBox;
    m_modeCombo->setObjectName(QStringLiteral("cdnModeCombo"));
    m_modeCombo->addItem(tr("DNS ECS"), QString::fromLatin1(net::kCdnDnsModeEcs));
    m_modeCombo->addItem(tr("HTTP DNS"), QString::fromLatin1(net::kCdnDnsModeHttpDns));
    m_modeCombo->setToolTip(tr("DNS ECS 为默认方案：向 119.29.29.29 / 223.5.5.5\n"
                               "发带 ECS 的 UDP DNS 查询\n"
                               "HTTP DNS 为备选方案：走 HTTP 80 接口\n"
                               "按代表客户端 IP 实时调度\n"
                               "地域仅为建议值，CDN 节点以实际获取的为准"));

    m_regionCombo = new QComboBox;
    m_regionCombo->setObjectName(QStringLiteral("cdnRegionCombo"));
    m_regionCombo->setToolTip(tr("按省份选择目标地域，含电信/联通/移动三家代表网段\n"
                                 "DNS ECS 用网段构造 ECS 报文\n"
                                 "HTTP DNS 用同网段代表客户端 IP\n"
                                 "地域仅为建议值，CDN 节点以实际获取的为准"));

    m_modeCombo->setAccessibleName(tr("解析方式"));
    m_regionCombo->setAccessibleName(tr("地域"));

    m_ipCombo = new QComboBox;
    m_ipCombo->setObjectName(QStringLiteral("cdnNodeCombo"));
    m_ipCombo->setToolTip(tr("DNS 解析或测试通过的 CDN 节点；选中项作为代理 IP\n"
                             "地域仅为建议值，CDN 节点以实际获取的为准"));

    m_ipCombo->setAccessibleName(tr("可选 CDN 节点"));

    m_ipEdit = new QPlainTextEdit;
    m_ipEdit->setPlaceholderText(tr("每行一个 IP，例如：\n1.2.3.4\n2001:db8::1"));
    m_ipEdit->setMinimumHeight(app::ui::kCdnIpEditMinHeight);
    m_ipEdit->setToolTip(tr("仅用于「测试节点」手动输入；实际使用的节点由上方下拉框选择并点“应用节点”生效；# 开头的行会被忽略"));

    m_testPb = new QPushButton(tr("测试节点"));
    m_testPb->setToolTip(tr("只测试不启用：按 kyfw.12306.cn 校验证书，3 秒超时"));

    m_applyPb = new QPushButton(tr("应用节点"));
    m_applyPb->setObjectName(QStringLiteral("cdnApplyButton"));
    m_applyPb->setProperty("dirty", false);
    m_applyPb->setToolTip(tr("把当前选中节点投递给本地代理；未启用时仅保存配置，不自动启动代理"));

    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("cdnSummary"));
    m_testResult = new QLabel;
    m_testResult->setObjectName(QStringLiteral("cdnTestResult"));
    m_testResult->setProperty("state", QStringLiteral("pending"));
    m_testResult->setWordWrap(true);
    // I87：启用被拒原因就近显示在复选框下方，不混进远端测试结果标签。
    m_enableRejectHint = new QLabel;
    m_enableRejectHint->setObjectName(QStringLiteral("cdnEnableHint"));
    m_enableRejectHint->setWordWrap(true);
    m_enableRejectHint->hide();

    QLabel *hint = new QLabel(tr("启用后 kyfw.12306.cn 的请求经本地 CONNECT 代理转发；"
                                 "代理只决定连接哪个 IP，不解密 TLS，也不改 Cookie 域。"
                                 "关闭时自动停止代理子进程并恢复直连。"));
    hint->setWordWrap(true);
    hint->setObjectName(QStringLiteral("settingsHint"));

    connect(m_enableCb, &QCheckBox::toggled, this, [this](bool checked) {
        core::ConfigService &setting = m_settings;
        if (checked) {
            // M-13：没有可用选中节点时拒绝启用，避免勾选态与 enabled=true 落盘
            // 但代理无法启动（parseConfig 拒绝）的状态分叉。
            const QString selectedIp =
                setting.value(core::kCdnProxySelectedIp, QString()).toString().trimmed();
            if (selectedIp.isEmpty()) {
                const QSignalBlocker block(m_enableCb);
                m_enableCb->setChecked(false);
                refreshControlsEnabled();
                setCdnStatus(m_enableRejectHint,
                             tr("请先解析或选择可用节点，再启用 CDN 节点调度。"), "error");
                return;
            }
        }
        setCdnStatus(m_enableRejectHint, QString(), "pending");
        setting.setValue(core::kCdnProxyEnabled, checked);
        refreshControlsEnabled();
        refreshSummary();
        emit cdnConfigChanged();
        // 从关到开：触发一次 DNS 地址解析，把节点补进下拉单选框。
        // 初始化时 QSignalBlocker 已挡住 toggled，不会在构建期误触发。
        if (checked) {
            setCdnBusy(true);
            setCdnStatus(m_testResult, tr("正在按所选解析方式获取节点…"), "pending");
            emit cdnEnabledFromOff();
            // CDN 关闭时启动不查地理位置；从关到开时补查下拉框里尚无位置文字的条目
            // （如恢复首项），后续 DNS 新节点仍由 appendDnsAddresses 继续触发补查。
            requestLocationsForPending();
        } else {
            // L-20：关闭 CDN 时取消在途 DNS：否则迟到的回包会把「已关闭」的提示
            // 覆盖成「DNS 解析完成」，还会自动选中新节点并改写已应用节点。
            emit cdnDnsCancelRequested();
            setCdnStatus(m_testResult, tr("已关闭 CDN 节点调度，请求恢复直连。"), "pending");
        }
    });
    connect(m_portSb, qOverload<int>(&QSpinBox::valueChanged), this, [this](int port) {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCdnProxyPort, port);
        emit cdnConfigChanged();
    });
    // IP 列表去抖 500ms 再落盘：否则每敲一个字符就把半截地址写配置并触发
    // 写观察者/保存链路。真正失焦由关闭页面前 commitPendingEdits 兜底。
    m_ipSaveTimer = new QTimer(this);
    m_ipSaveTimer->setSingleShot(true);
    m_ipSaveTimer->setInterval(500);
    connect(m_ipSaveTimer, &QTimer::timeout, this, [this]() {
        if (m_ipEdit == nullptr) {
            return;
        }
        m_settings.setValue(core::kCdnProxyIpList, m_ipEdit->toPlainText());
        refreshSummary();
    });
    connect(m_ipEdit, &QPlainTextEdit::textChanged, this, [this]() {
        refreshSummary();
        if (m_ipSaveTimer != nullptr) {
            m_ipSaveTimer->start();
        }
    });
    connect(m_ipCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int index) {
                if (index < 0) {
                    return;
                }
                const QString ip = currentSelectedIp();
                if (ip.isEmpty()) {
                    return;
                }
                // M-6：切换只改下拉的待选状态，不写 kCdnProxySelectedIp。
                // 「已应用节点」只由「应用节点」按钮改写：否则改端口/切启用/重启
                // 都会把尚未确认的选择悄悄带上线（界面说未生效，实际已换节点）。
                refreshSummary();
                // 第 11 条：切换只改选中项，真正生效统一由「应用节点」按钮触发，
                // 避免"选择即生效"与"点击应用节点生效"两套语义并存。
                // L61：切换节点只标记应用按钮为未应用态以强调还需点击应用。
                // 只有选中的 IP 与配置里已应用的不同才算"有未应用更改"；
                // 切走再切回当前已应用节点不应提示 dirty。
                const QString appliedIp =
                    m_settings.value(core::kCdnProxySelectedIp, QString()).toString().trimmed();
                setApplyDirty(ip != appliedIp);
                setCdnStatus(m_testResult,
                             tr("已选中节点 %1，点击“应用节点”生效。").arg(ip), "pending");
            });
    connect(m_regionCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int index) {
                if (index < 0 || m_regionCombo == nullptr) {
                    return;
                }
                const QString key = m_regionCombo->itemData(index).toString();
                core::ConfigService &setting = m_settings;
                setting.setValue(core::kCdnDnsRegion, key);
                setCdnBusy(true);
                setCdnStatus(m_testResult, tr("正在获取该地域 CDN 节点…"), "pending");
                // 只解析节点、不自动启用代理；结果由 appendDnsAddresses 入框。
                emit cdnRegionDnsRequested(key);
            });
    connect(m_modeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int index) {
                if (index < 0 || m_modeCombo == nullptr || m_regionCombo == nullptr) {
                    return;
                }
                core::ConfigService &setting = m_settings;
                setting.setValue(core::kCdnDnsMode, m_modeCombo->itemData(index).toString());
                const int regionIndex = m_regionCombo->currentIndex();
                const QString key = regionIndex < 0 ? QString()
                    : m_regionCombo->itemData(regionIndex).toString();
                setCdnBusy(true);
                setCdnStatus(m_testResult, tr("正在按所选解析方式获取节点…"), "pending");
                // 切换模式后按当前地域重新解析，不自动启用代理。
                emit cdnRegionDnsRequested(key);
            });
    connect(m_testPb, &QPushButton::clicked, this, [this]() {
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
        setCdnBusy(true);
        setCdnStatus(m_testResult, tr("正在测试 %1 个节点…").arg(count), "pending");
        emit cdnTestRequested(text);
    });
    connect(m_applyPb, &QPushButton::clicked, this, [this]() {
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kCdnProxyIpList, m_ipEdit->toPlainText());
        const QString ip = currentSelectedIp();
        // I87：无选中节点时阻断“应用节点”，不发 cdnConfigChanged。
        if (ip.isEmpty()) {
            setCdnStatus(m_testResult, tr("请先选择可用节点，再点击“应用节点”。"), "error");
            return;
        }
        setting.setValue(core::kCdnProxySelectedIp, ip);
        refreshSummary();
        setApplyDirty(false);
        // M-13：未启用时只保存配置，不写 enabled=true、不触发代理重建。
        if (m_enableCb != nullptr && m_enableCb->isChecked()) {
            emit cdnConfigChanged();
            setCdnStatus(m_testResult, // M-7：应用后节点还要经网络侧探测/代理切换才真正生效，这里不谎报成功。
                             tr("已提交节点 %1，正在验证并生效…").arg(ip), "success");
        } else {
            setCdnStatus(m_testResult,
                         tr("CDN 未启用，已保存节点配置；勾选“启用 CDN 节点调度”后生效。"),
                         "pending");
        }
    });

    core::ConfigService &setting = m_settings;
    {
        const QSignalBlocker enableBlock(m_enableCb);
        const QSignalBlocker portBlock(m_portSb);
        const QSignalBlocker ipBlock(m_ipEdit);
        const QSignalBlocker comboBlock(m_ipCombo);
        const QSignalBlocker regionBlock(m_regionCombo);
        const QSignalBlocker modeBlock(m_modeCombo);
        // 恢复解析模式：缺省 DNS ECS。
        const QString savedMode = setting.value(core::kCdnDnsMode,
            QString::fromLatin1(net::kCdnDnsModeEcs)).toString();
        int savedModeIndex = 0;
        for (int i = 0; i < m_modeCombo->count(); ++i) {
            if (m_modeCombo->itemData(i).toString() == savedMode) {
                savedModeIndex = i;
                break;
            }
        }
        m_modeCombo->setCurrentIndex(savedModeIndex);
        // 填充地域列表：显示名给用户，itemData 存稳定 key。
        const QString savedRegion = setting.value(core::kCdnDnsRegion, QString()).toString();
        int savedRegionIndex = 0;
        int regionIndex = 0;
        for (const net::CdnDnsRegion &region : net::cdnDnsRegions()) {
            m_regionCombo->addItem(region.name, region.key);
            if (region.key == savedRegion) {
                savedRegionIndex = regionIndex;
            }
            ++regionIndex;
        }
        m_regionCombo->setCurrentIndex(savedRegionIndex);
        m_enableCb->setChecked(setting.value(core::kCdnProxyEnabled, false).toBool());
        m_portSb->setValue(setting.value(core::kCdnProxyPort, 8899).toInt());
        m_ipEdit->setPlainText(setting.value(core::kCdnProxyIpList, QString()).toString());
        // 上次选中的节点直接作为第 0 项恢复；初始化不触发配置写入/代理重启。
        const QString selected = setting.value(core::kCdnProxySelectedIp, QString()).toString();
        if (!selected.isEmpty()) {
            m_ipCombo->addItem(selected, selected);
            m_ipComboIndex.insert(selected, 0);
        }
    }
    refreshControlsEnabled();
    refreshSummary();

    // L63：CDN 表单改 QFormLayout，标签统一右对齐并与字段 buddy 关联。
    QFormLayout *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    const auto addFormRow = [form](const QString &text, QWidget *field) {
        QLabel *label = new QLabel(text);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setBuddy(field);
        form->addRow(label, field);
    };
    addFormRow(tr("代理端口"), m_portSb);
    addFormRow(tr("解析方式"), m_modeCombo);
    addFormRow(tr("地域"), m_regionCombo);
    addFormRow(tr("可选 CDN 节点"), m_ipCombo);

    m_ipEdit->setAccessibleName(tr("手动测试 IP"));
    QLabel *ipListLabel = new QLabel(tr("手动测试 IP（每行一个，只用于测试节点）"));
    ipListLabel->setBuddy(m_ipEdit);

    QVBoxLayout *layout = new QVBoxLayout;
    layout->addWidget(hint);
    layout->addWidget(m_enableCb);
    layout->addWidget(m_enableRejectHint);
    layout->addLayout(form);
    layout->addWidget(ipListLabel);
    layout->addWidget(m_ipEdit);
    layout->addWidget(m_summary);
    layout->addWidget(m_testResult);
    QHBoxLayout *buttonRow = new QHBoxLayout;
    buttonRow->addStretch();
    buttonRow->addWidget(m_testPb);
    buttonRow->addWidget(m_applyPb);
    layout->addLayout(buttonRow);
    layout->addStretch();

    QWidget *widget = new QWidget;
    widget->setLayout(layout);
    tab->addTab(widget, tr("CDN 设置"));
}

void CdnSettingsPage::showTestResult(const QStringList &available, const QStringList &rejected)
{
    // 测试通过的 IP 进下拉单选框，并走同一条地理位置查询链路；
    // 未通过的只在结果里显示，不入框。
    addAddressesToCombo(available);
    // 查「所有还没带位置文字的条目」而非仅本次新增，避免与启动补查/上一批
    // 查询互相作废代次时把首项或新增项漏掉。
    requestLocationsForPending();
    if (m_testResult == nullptr) {
        return;
    }
    setCdnBusy(false);
    const int total = available.size() + rejected.size();
    if (total == 0) {
        setCdnStatus(m_testResult,
                     tr("测试完成：没有可测试的 IP（检查格式是否为每行一个）。"), "error");
        return;
    }
    const auto brief = [](const QStringList &items) {
        const QString head = QStringList(items.mid(0, 5)).join(QLatin1String(", "));
        return items.size() > 5 ? tr("%1 等 %2 个").arg(head).arg(items.size()) : head;
    };
    if (available.isEmpty()) {
        setCdnStatus(m_testResult,
                     tr("测试完成：0/%1 可用，节点均不可用：%2")
                         .arg(total).arg(brief(rejected)), "error");
        return;
    }
    setCdnStatus(m_testResult,
                 tr("测试完成：%1/%2 可用：%3")
                     .arg(available.size()).arg(total).arg(brief(available)), "success");
}

void CdnSettingsPage::appendDnsAddresses(const QStringList &addresses)
{
    // DNS 结果只进下拉单选框：编辑框保持用户手动输入，不被自动回写。
    const QStringList added = addAddressesToCombo(addresses);
    // 统一查「所有还没带位置文字的条目」：既含本次新增，也含 build() 阶段
    // 从配置恢复、尚未补查位置的首项。
    requestLocationsForPending();
    // M-11/M-12：无论有无新增都必须写终态，否则空结果/全部重复会让文案
    // 永久停在「正在获取…」。
    if (m_testResult == nullptr) {
        return;
    }
    const QString selected = currentSelectedIp();
    const QString selectedText = selected.isEmpty() ? tr("无") : selected;
    setCdnBusy(false);
    if (addresses.isEmpty()) {
        setCdnStatus(m_testResult,
                     tr("DNS 解析完成：未获取到节点，请检查网络或解析方式。"), "error");
    } else if (added.isEmpty()) {
        setCdnStatus(m_testResult,
                     tr("DNS 解析完成：%1 个节点均已在列表中，当前选中：%2；"
                        "可在下拉框切换并点“应用节点”。")
                         .arg(addresses.size()).arg(selectedText), "success");
    } else {
        setCdnStatus(m_testResult,
                     tr("DNS 解析完成：新增 %1 个可选节点，已选中：%2"
                        "（点击“应用节点”生效）。")
                         .arg(added.size()).arg(selectedText), "success");
    }
}

bool CdnSettingsPage::hasUnappliedChanges() const
{
    return m_applyPb != nullptr && m_applyPb->property("dirty").toBool();
}

void CdnSettingsPage::setApplyDirty(bool dirty)
{
    if (m_applyPb == nullptr) {
        return;
    }
    if (m_applyPb->property("dirty").toBool() == dirty) {
        return;
    }
    m_applyPb->setProperty("dirty", dirty);
    m_applyPb->setAccessibleDescription(dirty ? tr("有尚未应用的节点更改") : QString());
    m_applyPb->setToolTip(dirty
        ? tr("节点已切换但尚未应用；点击“应用节点”后新节点才会生效")
        : tr("把当前选中节点投递给本地代理；未启用时仅保存配置，不自动启动代理"));
    if (m_applyPb->style() != nullptr) {
        app::theme::repolish(m_applyPb);
    }
    m_applyPb->update();
}

void CdnSettingsPage::clearStaleProgress()
{
    // 请求仍在进行中（窗口只是隐藏后重新显示）时不得把「正在…」改判成失败
    // 并解锁按钮，否则用户可以重复发同一请求，真正应答随后又到达。
    if (m_busy) {
        return;
    }
    setCdnBusy(false);
    if (m_testResult != nullptr && m_testResult->text().contains(QStringLiteral("正在"))) {
        setCdnStatus(m_testResult,
                     tr("DNS 解析未完成，可重新选择地域或解析方式重试。"), "error");
    }
}

void CdnSettingsPage::updateDnsAddressLocation(const QString &ip, const QString &location)
{
    if (m_ipCombo == nullptr || ip.isEmpty() || location.isEmpty()) {
        return;
    }
    // L-19：用 IP→索引哈希直达条目，替代逐条线性扫描——地理位置回包逐 IP 到达，
    // 旧实现每条回包都全表扫描，一批 n 条就是 O(n²)。哈希命中后再核对一次
    // itemData，防御索引漂移（正常情况下条目只增不删，索引始终有效）。
    const auto it = m_ipComboIndex.constFind(ip);
    if (it == m_ipComboIndex.cend()) {
        return;
    }
    const int i = it.value();
    if (i >= 0 && i < m_ipCombo->count()
        && m_ipCombo->itemData(i).toString() == ip) {
        m_ipCombo->setItemText(i, QStringLiteral("%1 - %2").arg(ip, location));
    }
}

void CdnSettingsPage::showApplyResult(const net::CdnApplyResult &result)
{
    if (m_testResult == nullptr) {
        return;
    }
    using Status = net::CdnApplyResult::Status;
    const auto brief = [](const QStringList &items) {
        const QString head = QStringList(items.mid(0, 5)).join(QLatin1String(", "));
        return items.size() > 5 ? tr("%1 等 %2 个").arg(head).arg(items.size()) : head;
    };
    switch (result.status) {
    case Status::Disabled:
        setCdnStatus(m_testResult,
                     tr("已关闭 CDN 节点调度：代理已停止，请求恢复直连。"), "success");
        break;
    case Status::ParseError:
        setCdnStatus(m_testResult,
                     tr("CDN 配置未生效：%1").arg(result.detail), "error");
        break;
    case Status::ProbeFailed:
        setCdnStatus(m_testResult,
                     tr("节点探测失败：没有可用节点，当前保持直连；可重新解析或"
                        "手动测试后再应用。"), "error");
        break;
    case Status::ProbePassed:
        setCdnStatus(m_testResult,
                     tr("节点 %1 探测通过，已提交本地代理，等待就绪确认…")
                         .arg(brief(result.addresses)), "pending");
        break;
    case Status::Applied:
        setCdnStatus(m_testResult,
                     tr("CDN 已生效：本地代理就绪，正在经节点 %1 转发。")
                         .arg(brief(result.addresses)), "success");
        break;
    case Status::StartFailed:
        setCdnStatus(m_testResult,
                     tr("CDN 代理启动失败：%1").arg(result.detail), "error");
        break;
    }
}

void CdnSettingsPage::showRegionDnsResult(const QString &message)
{
    setCdnBusy(false);
    setCdnStatus(m_testResult, message,
                 message.contains(QStringLiteral("取消")) || message.contains(QStringLiteral("失败"))
                     ? "error" : "pending");
}

QStringList CdnSettingsPage::addAddressesToCombo(const QStringList &addresses)
{
    QStringList added;
    if (m_ipCombo == nullptr) {
        return added;
    }
    core::ConfigService &setting = m_settings;
    // L-19：去重集合直接用 IP→索引哈希，不再每次全表扫描下拉框。
    QSet<QString> seen;
    for (auto it = m_ipComboIndex.cbegin(); it != m_ipComboIndex.cend(); ++it) {
        seen.insert(it.key());
    }
    // #9：整个填充过程屏蔽信号。空下拉框第一次 addItem 会自动选中第 0 项并
    // 发出 currentIndexChanged，进而写 selectedIp 并触发一次探测/代理重建。
    // 用户主动切换节点才应触发，填充阶段一律不触发。
    const QSignalBlocker comboBlock(m_ipCombo);
    for (const QString &address : addresses) {
        const QString ip = address.trimmed();
        if (ip.isEmpty() || seen.contains(ip)) {
            continue;
        }
        seen.insert(ip);
        m_ipCombo->addItem(ip, ip);
        m_ipComboIndex.insert(ip, m_ipCombo->count() - 1);
        added.append(ip);
    }
    if (!added.isEmpty()) {
        // M-6：自动选中只在「还没有已应用节点」时发生；有已应用节点时保留原选择，
        // 只把新节点补进列表。旧实现无条件选中首条新增项并改写持久化键，
        // 会把用户已应用的节点顶掉（界面/配置/运行态三者错位）。
        const QString applied = setting.value(core::kCdnProxySelectedIp, QString())
                                    .toString().trimmed();
        const bool hasApplied = !applied.isEmpty() && m_ipCombo->findData(applied) >= 0;
        if (!hasApplied) {
            const int firstAdded = m_ipCombo->findData(added.first());
            if (firstAdded >= 0) {
                m_ipCombo->setCurrentIndex(firstAdded);
            }
        }
        // 无论是否自动选中都不写持久化键：生效统一由「应用节点」按钮完成。
    }
    refreshSummary();
    return added;
}

QString CdnSettingsPage::currentSelectedIp() const
{
    if (m_ipCombo == nullptr) {
        return QString();
    }
    const int index = m_ipCombo->currentIndex();
    return index < 0 ? QString() : m_ipCombo->itemData(index).toString();
}

QStringList CdnSettingsPage::pendingLocationIps() const
{
    QStringList pending;
    if (m_ipCombo == nullptr) {
        return pending;
    }
    for (int i = 0; i < m_ipCombo->count(); ++i) {
        const QString ip = m_ipCombo->itemData(i).toString();
        // 位置回填后条目文本变成「ip - 位置」，与 itemData（纯 IP）不同。
        // 文本仍等于纯 IP 说明还没带位置，需要（重新）查询。
        if (!ip.isEmpty() && m_ipCombo->itemText(i) == ip) {
            pending.append(ip);
        }
    }
    return pending;
}

void CdnSettingsPage::requestLocationsForPending()
{
    const QStringList pending = pendingLocationIps();
    if (!pending.isEmpty()) {
        emit cdnLocationRequested(pending);
    }
}

void CdnSettingsPage::refreshControlsEnabled()
{
    // M-13：把「配置可编辑/可测试」与「代理已启用」拆开。关闭态仍可编辑端口、
    // 解析方式、地域、节点并测试/解析；只有勾选启用才写 enabled=true 并启动代理。
    // testPb / applyPb 也纳入统一管理，杜绝按钮可点但输入全禁用的死路。
    if (m_portSb != nullptr) {
        m_portSb->setEnabled(true);
    }
    if (m_modeCombo != nullptr) {
        m_modeCombo->setEnabled(true);
    }
    if (m_regionCombo != nullptr) {
        m_regionCombo->setEnabled(true);
    }
    if (m_ipCombo != nullptr) {
        m_ipCombo->setEnabled(true);
    }
    if (m_ipEdit != nullptr) {
        m_ipEdit->setEnabled(true);
    }
    if (m_testPb != nullptr) {
        m_testPb->setEnabled(true);
    }
    if (m_applyPb != nullptr) {
        m_applyPb->setEnabled(true);
    }
}

void CdnSettingsPage::setCdnBusy(bool busy)
{
    m_busy = busy;
    if (m_testPb != nullptr) {
        m_testPb->setEnabled(!busy);
        m_testPb->setText(busy ? tr("测试中…") : tr("测试节点"));
    }
    if (m_applyPb != nullptr) {
        m_applyPb->setEnabled(!busy);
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
    const QString selected = currentSelectedIp();
    m_summary->setText(tr("可选节点 %1 个，当前选中：%2；手动测试 IP %3 个。"
                          "点击“应用节点”后代理只使用选中项。")
                           .arg(m_ipCombo != nullptr ? m_ipCombo->count() : 0)
                           .arg(selected.isEmpty() ? tr("无") : selected)
                           .arg(count));
}

} // namespace app
