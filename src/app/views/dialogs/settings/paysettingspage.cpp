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
#include <QCheckBox>
#include "core/domain/pay_setting.h"
#include "app/views/widgets/customlabel.h"


namespace app {

PaySettingsPage::PaySettingsPage(core::ConfigService &settings, const ConfigData *config,
                                 app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void PaySettingsPage::build(QTabWidget *tab)
{
    QVBoxLayout *vlayout = new QVBoxLayout;
    MultiAreaLabel *mlabel = new MultiAreaLabel(tab, 12);
    QCheckBox *activePayCB = new QCheckBox(_("主动唤起支付（非自动支付，仅打开支付页面，仍需手动支付）"));
    connect(activePayCB, &QCheckBox::toggled, this, [this, mlabel](bool checked) {
        m_settings.setValue(core::kPaySettingActivePay, checked);
        if (checked) {
            mlabel->show();
        } else {
            mlabel->hide();
        }
        emit optionalSettingChanged();
    });

    QStringList bankFiles = {
                             ":/icon/images/bank_zfb.png",
                             ":/icon/images/bank_wx.png",
                             ":/icon/images/bank_zgyl.png",
                             ":/icon/images/bank_gsyh.png",
                            ":/icon/images/bank_nyyh.png",
                            ":/icon/images/bank_zgyh.png",
                            ":/icon/images/bank_jsyh.png",
                            ":/icon/images/bank_zsyh.png",
                            ":/icon/images/bank_ycyh.png",
                            ":/icon/images/bank_jtyh.png",
                            ":/icon/images/bank_ztytk.png",
                            ":/icon/images/bank_wk.png"
    };
    mlabel->setAreasPixmap(bankFiles);
    const QStringList bankNames = {
        _("支付宝"), _("微信"), _("中国银联"), _("工商银行"),
        _("农业银行"), _("中国银行"), _("建设银行"), _("招商银行"),
        _("邮储银行"), _("交通银行"), _("中铁网络"), _("网银支付")
    };
    for (int i = 0; i < bankNames.size() && i < mlabel->areaCount(); ++i) {
        mlabel->setAreaAccessibleName(i, bankNames.at(i));
    }
    connect(mlabel, &MultiAreaLabel::clicked, this, [this, mlabel]() {
        const int areaSel = mlabel->areaSelected();
        if (areaSel < EPAYMETHODMAX) {
            core::ConfigService &setting = m_settings;
            setting.setValue(core::kPaySettingPayMethod, areaSel);
        }
    });
    core::ConfigService &setting = m_settings;
    bool checked = setting.value(core::kPaySettingActivePay, false).value<bool>();
    activePayCB->setChecked(checked);
    if (!checked) {
        mlabel->hide();
    }
    int payMethod = setting.value(core::kPaySettingPayMethod, 0).value<int>();
    mlabel->setAreaSelected(payMethod);

    vlayout->addWidget(activePayCB);
    // MultiAreaLabel 自带布局并由 Qt 父树管理：必须把整个 widget 加进来，
    // 不能把它的内部 layout 抽出来 addLayout（那会让布局树重复拥有栈上对象）。
    vlayout->addWidget(mlabel);
    vlayout->addStretch();
    QWidget *widget = new QWidget;
    widget->setLayout(vlayout);
    tab->addTab(widget, tr("支付设置"));
}

} // namespace app
