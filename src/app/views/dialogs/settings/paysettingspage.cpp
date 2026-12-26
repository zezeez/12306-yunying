#include "app/views/dialogs/settings/paysettingspage.h"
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
#include "core/domain/pay_setting.h"
#include "app/views/widgets/customlabel.h"


namespace app {

namespace {

// L76：图标与名称统一按 PayMethodE 枚举槽位组织，避免靠两张平行数组下标对齐时错位。
// 末尾两项此前误写成“中铁网络”/“网银支付”，实际是 EZHONGTIEYTPAY（中铁银通卡）
// 与 EVISAPAY（VISA 国际卡）。
struct PayBankSpec {
    PayMethodE method;
    const char *iconPath;
    const char *nameSource;
};

const PayBankSpec kPayBanks[] = {
    { EALIPAY, ":/icon/images/bank_zfb.png", QT_TR_NOOP("支付宝") },
    { EWXPAY, ":/icon/images/bank_wx.png", QT_TR_NOOP("微信") },
    { EUNIONPAY, ":/icon/images/bank_zgyl.png", QT_TR_NOOP("中国银联") },
    { EGONGSHANGYHPAY, ":/icon/images/bank_gsyh.png", QT_TR_NOOP("工商银行") },
    { ENONGYEYHPAY, ":/icon/images/bank_nyyh.png", QT_TR_NOOP("农业银行") },
    { EZHONGGUOYHPAY, ":/icon/images/bank_zgyh.png", QT_TR_NOOP("中国银行") },
    { EJIANSHEYHPAY, ":/icon/images/bank_jsyh.png", QT_TR_NOOP("建设银行") },
    { EZHAOSHANGYHPAY, ":/icon/images/bank_zsyh.png", QT_TR_NOOP("招商银行") },
    { EYOUCHUYHPAY, ":/icon/images/bank_ycyh.png", QT_TR_NOOP("邮储银行") },
    { EJIAOTONGYHPAY, ":/icon/images/bank_jtyh.png", QT_TR_NOOP("交通银行") },
    { EZHONGTIEYTPAY, ":/icon/images/bank_ztytk.png", QT_TR_NOOP("中铁银通") },
    { EVISAPAY, ":/icon/images/bank_wk.png", QT_TR_NOOP("VISA 国际卡") },
};

static_assert(static_cast<int>(sizeof(kPayBanks) / sizeof(kPayBanks[0]))
                  == static_cast<int>(EPAYMETHODMAX),
              "kPayBanks must cover every PayMethodE value");

} // namespace

PaySettingsPage::PaySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                 app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void PaySettingsPage::build(QTabWidget *tab)
{
    QVBoxLayout *vlayout = new QVBoxLayout;
    MultiAreaLabel *mlabel = new MultiAreaLabel(tab, EPAYMETHODMAX);
    mlabel->setObjectName(QStringLiteral("payMethodAreas"));

    // 按枚举值落槽（而非按表行序追加），即使将来表内顺序被调整也不会错位。
    QStringList bankFiles(EPAYMETHODMAX);
    QStringList bankNames(EPAYMETHODMAX);
    for (const PayBankSpec &spec : kPayBanks) {
        const int slot = static_cast<int>(spec.method);
        if (slot >= 0 && slot < EPAYMETHODMAX) {
            bankFiles[slot] = QString::fromLatin1(spec.iconPath);
            bankNames[slot] = tr(spec.nameSource);
        }
    }
    mlabel->setAreasPixmap(bankFiles);
    for (int i = 0; i < bankNames.size() && i < mlabel->areaCount(); ++i) {
        mlabel->setAreaAccessibleName(i, bankNames.at(i));
    }

    // L64：栅格上方给出可见的当前支付方式文本，读屏/色弱用户不依赖逐格探索。
    QLabel *payMethodTitle = new QLabel(tab);
    payMethodTitle->setObjectName(QStringLiteral("payMethodTitle"));
    payMethodTitle->setBuddy(mlabel);
    const auto refreshPayMethodTitle = [this, payMethodTitle, mlabel, bankNames]() {
        const int sel = mlabel->areaSelected();
        const QString current = (sel >= 0 && sel < bankNames.size())
            ? bankNames.at(sel) : tr("未选择");
        payMethodTitle->setText(tr("支付方式（当前：%1）").arg(current));
    };

    QCheckBox *activePayCB = new QCheckBox(_("主动唤起支付（非自动支付，仅打开支付页面，仍需手动支付）"));
    activePayCB->setObjectName(QStringLiteral("activePayCheckBox"));
    connect(activePayCB, &QCheckBox::toggled, this,
            [this, mlabel, payMethodTitle](bool checked) {
                m_settings.setValue(core::kPaySettingActivePay, checked);
                mlabel->setVisible(checked);
                payMethodTitle->setVisible(checked);
                emit optionalSettingChanged();
            });

    connect(mlabel, &MultiAreaLabel::clicked, this,
            [this, mlabel, refreshPayMethodTitle](int) {
                const int areaSel = mlabel->areaSelected();
                if (areaSel >= 0 && areaSel < EPAYMETHODMAX) {
                    core::ConfigService &setting = m_settings;
                    setting.setValue(core::kPaySettingPayMethod, areaSel);
                }
                refreshPayMethodTitle();
            });
    core::ConfigService &setting = m_settings;
    const bool checked = setting.value(core::kPaySettingActivePay, false).value<bool>();
    activePayCB->setChecked(checked);
    mlabel->setVisible(checked);
    payMethodTitle->setVisible(checked);

    int payMethod = setting.value(core::kPaySettingPayMethod, 0).value<int>();
    if (payMethod < 0 || payMethod >= EPAYMETHODMAX) {
        payMethod = 0;
    }
    mlabel->setAreaSelected(payMethod);
    refreshPayMethodTitle();

    vlayout->addWidget(activePayCB);
    vlayout->addWidget(payMethodTitle);
    // MultiAreaLabel 自带布局并由 Qt 父树管理：必须把整个 widget 加进来，
    // 不能把它的内部 layout 抽出来 addLayout（那会让布局树重复拥有栈上对象）。
    vlayout->addWidget(mlabel);
    vlayout->addStretch();
    QWidget *widget = new QWidget;
    widget->setLayout(vlayout);
    tab->addTab(widget, tr("支付设置"));
}

} // namespace app
