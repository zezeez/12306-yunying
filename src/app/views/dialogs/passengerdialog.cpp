#include "app/views/dialogs/passengerdialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/domain/literals.h"
#include "app/state/selectionmodel.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QRadioButton>
#include <QButtonGroup>
#include <QCheckBox>
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"

PassengerDialog::PassengerDialog(net::NetworkExecutor *executor, IQueryService *query,
                                 SelectionModel *selection, const ConfigData *config,
                                 core::ConfigService &configService, QWidget *parent) :
    QDialog(parent)
    , m_executor(executor)
    , m_query(query)
    , m_configService(configService)
{
    m_config = config;
    m_selection = selection;
    dListWidget = new DoubleListWidget;
}

PassengerDialog::~PassengerDialog()
{
}

void PassengerDialog::setUp()
{
    // 初始化阶段只回填控件，不把控件初值写回磁盘。
    core::ConfigService::ConfigWriteGuard writeGuard;

    dListWidget->setListMinimumWidth(100);
    dListWidget->setLeftTitle(tr("未选中的乘车人："));
    dListWidget->setRightTitle(tr("已选中的乘车人："));
    connect(dListWidget, &DoubleListWidget::listCountChanged, this, &PassengerDialog::updateSelectedTips);

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(dListWidget);

    QVBoxLayout *vLayout4 = new QVBoxLayout;
    QButtonGroup *btnGroup = new QButtonGroup;
    QLabel *label = new QLabel(tr("余票不足时："));
    vLayout4->addWidget(label);
    QRadioButton *rbPartial = new QRadioButton(tr("部分提交（按选中乘车人的顺序）"));
    connect(rbPartial, &QRadioButton::toggled, this, [this] (bool checked) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kTicketPartialSubmit, checked);
    });
    btnGroup->addButton(rbPartial);
    vLayout4->addWidget(rbPartial);
    QRadioButton *rbNoSubmit = new QRadioButton(tr("不提交"));
    btnGroup->addButton(rbNoSubmit);
    vLayout4->addWidget(rbNoSubmit);

    // 记住上次的选择：原来这里无条件 setChecked(true)，重启即回落成"部分提交"。
    {
        // guard 期间 value() 以活模型为准；setChecked 触发的写入只同步模型、不落盘。
        core::ConfigService &setting = m_configService;
        const bool partial = setting.value(core::kTicketPartialSubmit, true).value<bool>();
        (partial ? rbPartial : rbNoSubmit)->setChecked(true);
    }
#if 0
    QCheckBox *chkBox = new QCheckBox(QStringLiteral("余票无座时不提交"));
    vLayout4->addWidget(chkBox);
#endif

    outvLayout->addLayout(vLayout4);

    QHBoxLayout *hLayout1 = new QHBoxLayout;
    hLayout1->addStretch();
    refreshPassengerPb = new QPushButton(tr("刷新"));
    connect(refreshPassengerPb, &QPushButton::clicked, this, &PassengerDialog::refreshPassengerInfo);
    refreshPassengerPb->setToolTip(tr("若左侧乘车人未显示请刷新一遍"));
    hLayout1->addWidget(refreshPassengerPb);
    QPushButton *pb = new QPushButton(tr("确定"));
    connect(pb, &QPushButton::clicked, this, &PassengerDialog::hide);
    hLayout1->addWidget(pb);
    hLayout1->addStretch();

    outvLayout->addLayout(hLayout1);

    setLayout(outvLayout);
    setWindowTitle(tr("选择乘车人"));
    syncSelection();
}

void PassengerDialog::refreshPassengerInfo()
{
    m_executor->post([query = m_query]() { query->getPassengerInfo(); });
}

void PassengerDialog::updateSelectedTips(int leftCount, int rightCount)
{
    QString tips = tr("已选%1/%2").arg(rightCount).arg(leftCount + rightCount);
    emit selectedTipsChanged(tips);
    syncSelection();
}

void PassengerDialog::syncSelection()
{
    if (!m_selection) {
        return;
    }
    QStringList names;
    const QStringList slist = dListWidget->rightListContent();
    // P1-6：保留完整显示串 name(票种) 作为选择身份。旧代码 split('(').first()
    // 丢掉票种，账户存在同名成人/学生时提交按姓名取第一条 → 错绑证件/漏人。
    for (const QString &item : slist) {
        names.append(item);
    }
    m_selection->setPassengers(names);
}

void PassengerDialog::addSelectedPassenger(const core::Passenger &passenger)
{
    dListWidget->addRightItem(passenger.displayName(), passenger);
}

void PassengerDialog::addUnSelectedPassenger(const core::Passenger &passenger)
{
    dListWidget->addLeftItem(passenger.displayName(), passenger);
}

void PassengerDialog::clearPassenger()
{
    dListWidget->clearList();
}

void PassengerDialog::enterGrabTicketMode()
{
    dListWidget->setDisableEdit();
    refreshPassengerPb->setEnabled(false);
}

void PassengerDialog::exitGrabTicketMode()
{
    dListWidget->setEnableEdit();
    refreshPassengerPb->setEnabled(true);
}
