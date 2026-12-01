#include "app/ui/dialog/passengerdialog.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"
#include "core/domain/literals.h"
#include "app/ui/selectionmodel.h"
#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QRadioButton>
#include <QButtonGroup>
#include <QCheckBox>
#include "net/networkexecutor.h"
#include "net/iqueryservice.h"

PassengerDialog::PassengerDialog(net::NetworkExecutor *executor, IQueryService *query, SelectionModel *selection, ConfigData *config, QWidget *parent) :
    QDialog(parent)
    , m_executor(executor)
    , m_query(query)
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
    dListWidget->setListMinimumWidth(100);
    dListWidget->setLeftTitle(tr("未选中的乘车人："));
    dListWidget->setRightTitle(tr("已选中的乘车人："));
    connect(dListWidget, &DoubleListWidget::listCountChanged, this, &PassengerDialog::updateSelectedTips);

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(dListWidget);

    QVBoxLayout *vLayout4 = new QVBoxLayout;
    QButtonGroup *btnGroup = new QButtonGroup;
    QLabel *label = new QLabel(QStringLiteral("余票不足时："));
    vLayout4->addWidget(label);
    QRadioButton *rbPartial = new QRadioButton(QStringLiteral("部分提交(按选中乘车人的顺序)"));
    connect(rbPartial, &QRadioButton::toggled, this, [this] (bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.ticketSetting.partialSubmit = checked;
        core::ConfigStore setting;
        setting.setValue(core::kTicketPartialSubmit, checked);
    });
    btnGroup->addButton(rbPartial);
    vLayout4->addWidget(rbPartial);
    QRadioButton *rbNoSubmit = new QRadioButton(QStringLiteral("不提交"));
    btnGroup->addButton(rbNoSubmit);
    vLayout4->addWidget(rbNoSubmit);

    // 记住上次的选择：原来这里无条件 setChecked(true)，重启即回落成“部分提交”。
    {
        core::ConfigStore setting;
        const bool partial = setting.value(core::kTicketPartialSubmit, true).value<bool>();
        (*m_config).grabSetting.ticketSetting.partialSubmit = partial;
        (partial ? rbPartial : rbNoSubmit)->setChecked(true);
    }
#if 0
    QCheckBox *chkBox = new QCheckBox(QStringLiteral("余票无座时不提交"));
    connect(chkBox, &QCheckBox::clicked, this, [&](bool checked) {
        ConfigData *configData = m_config;
        configData->grabSetting.ticketSetting.noSubmitNoSeat = checked;
    });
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
    const QStringList &slist = dListWidget->rightListContent();
    for (const QString &item : slist) {
        names.append(item.split('(')[0]);
    }
    m_selection->setPassengers(names);
}

void PassengerDialog::addSelectedPassenger(const QString &passengerName)
{
    dListWidget->addRightItem(passengerName, Qt::MatchExactly);
}

void PassengerDialog::addUnSelectedPassenger(const QString &passengerName)
{
    dListWidget->addLeftItem(passengerName, Qt::MatchExactly);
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
