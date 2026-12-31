#include "app/views/dialogs/passengerdialog.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/domain/literals.h"
#include "core/domain/order_limits.h"
#include "core/domain/passenger_type.h"
#include "core/domain/query_date.h"
#include "app/state/selectionmodel.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include <QAccessible>
#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QPushButton>
#include <QRadioButton>
#include <QButtonGroup>
#include <QCheckBox>
#include "net/transport/networkexecutor.h"
#include "net/contracts/ipassengerservice.h"

namespace {
// 乘车人身份的键语义由模板提供；DoubleListWidget 本身不认识 Passenger。
using PassengerKeys = DoubleListKeyAdapter<core::Passenger>;
} // namespace

PassengerDialog::PassengerDialog(net::NetworkExecutor *executor, IPassengerService *query,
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
    PassengerKeys::install(dListWidget);
}

PassengerDialog::~PassengerDialog()
{
}

void PassengerDialog::setUp()
{
    // 初始化阶段只回填控件，不把控件初值写回磁盘。
    core::ConfigService::ConfigWriteGuard writeGuard;

    dListWidget->setListMinimumWidth(100);
    dListWidget->setLeftEmptyText(tr("暂无常用乘车人，请先在 12306 官网/APP「常用联系人」中添加，再点刷新"));
    dListWidget->setLeftTitle(tr("未选中的乘车人："));
    dListWidget->setRightTitle(tr("已选中的乘车人："));
    connect(dListWidget, &DoubleListWidget::listCountChanged, this, &PassengerDialog::updateSelectedTips);
    // 上移/下移只改顺序，但"按选中乘车人的顺序提交"也让顺序成为选择的一部分。
    connect(dListWidget, &DoubleListWidget::listOrderChanged, this, &PassengerDialog::syncSelection);

    QVBoxLayout *outvLayout = new QVBoxLayout;
    outvLayout->addWidget(dListWidget);

    // 学生票模式票种限制提示：initDc 在 0X00 查询下只给学生票票种，
    // 已选成人不会进入提交串，必须让用户在选择界面就看到。
    m_studentHint = new QLabel(this);
    m_studentHint->setObjectName(QStringLiteral("studentTicketHint"));
    m_studentHint->setWordWrap(true);
    m_studentHint->hide();
    outvLayout->addWidget(m_studentHint);

    // initDc 的 maxTicketNum 限制：已选超过 19 人时显式提示分批下单。
    m_limitHint = new QLabel(this);
    m_limitHint->setObjectName(QStringLiteral("formError"));
    m_limitHint->setWordWrap(true);
    m_limitHint->hide();
    outvLayout->addWidget(m_limitHint);

    QVBoxLayout *vLayout4 = new QVBoxLayout;
    QButtonGroup *btnGroup = new QButtonGroup(this);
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

    // L60：抢票中除列表禁用外给出显式原因，并说明策略修改在下一轮生效。
    m_lockHint = new QLabel(tr("抢票进行中，乘车人选择已锁定；提交策略的修改将于下一轮生效"), this);
    m_lockHint->setObjectName(QStringLiteral("grabLockHint"));
    m_lockHint->setWordWrap(true);
    m_lockHint->hide();
    outvLayout->addWidget(m_lockHint);

    // M21：刷新失败在弹窗内可见，不再只靠 4 秒底部 Toast。
    m_refreshErrorLabel = new QLabel(this);
    m_refreshErrorLabel->setObjectName(QStringLiteral("formError"));
    m_refreshErrorLabel->setWordWrap(true);
    m_refreshErrorLabel->hide();
    outvLayout->addWidget(m_refreshErrorLabel);

    QHBoxLayout *hLayout1 = new QHBoxLayout;
    hLayout1->addStretch();
    refreshPassengerPb = new QPushButton(tr("刷新"));
    connect(refreshPassengerPb, &QPushButton::clicked, this, &PassengerDialog::refreshPassengerInfo);
    refreshPassengerPb->setToolTip(tr("若左侧乘车人未显示请刷新一遍"));
    hLayout1->addWidget(refreshPassengerPb);
    // M25：即时生效语义明示，不用“确定”暗示取消可撤销。
    QLabel *closeHint = new QLabel(tr("更改即时生效，关闭即可"), this);
    closeHint->setObjectName(QStringLiteral("settingsHint"));
    closeHint->setWordWrap(true);
    outvLayout->addWidget(closeHint);
    QPushButton *pb = new QPushButton(tr("完成"));
    pb->setObjectName(QStringLiteral("primaryButton"));
    pb->setDefault(true);
    pb->setAccessibleName(tr("完成并关闭乘车人选择"));
    connect(pb, &QPushButton::clicked, this, &PassengerDialog::hide);
    hLayout1->addWidget(pb);
    hLayout1->addStretch();

    outvLayout->addLayout(hLayout1);

    setLayout(outvLayout);
    setWindowTitle(tr("选择乘车人"));
    syncSelection();
}

void PassengerDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refreshHints();
}

void PassengerDialog::refreshHints()
{
    refreshStudentTicketHint();
    refreshPassengerLimitHint();
}

void PassengerDialog::refreshStudentTicketHint()
{
    if (m_studentHint == nullptr || m_config == nullptr) {
        return;
    }
    const bool studentTicket = core::studentTicketEnabled(
        m_configService.studentTicket(), m_config->getUserConfig().tourDate);
    if (!studentTicket) {
        m_studentHint->hide();
        return;
    }
    QStringList adults;
    for (const QVariant &key : dListWidget->rightListKeys()) {
        const core::Passenger passenger = key.value<core::Passenger>();
        if (!core::isStudentPassengerType(passenger.passType)) {
            adults.append(passenger.displayName());
        }
    }
    QString message = tr("学生票模式下只能提交学生身份的乘车人，不能提交成人；如果已选择的乘车人中包含成人，成人将不会提交。");
    if (!adults.isEmpty()) {
        message += tr(" 已选成人：%1，请从右侧移除。").arg(adults.join(QStringLiteral("、")));
    }
    m_studentHint->setText(message);
    m_studentHint->show();
}

void PassengerDialog::refreshPassengerLimitHint()
{
    if (m_limitHint == nullptr) {
        return;
    }
    const int count = static_cast<int>(dListWidget->rightListCount());
    if (count > core::kMaxPassengersPerOrder) {
        m_limitHint->setText(tr("单笔订单最多选择 %1 位乘车人；当前已选 %2 位，超出部分不会提交，请分批下单。")
                                 .arg(core::kMaxPassengersPerOrder).arg(count));
        m_limitHint->show();
    } else {
        m_limitHint->hide();
    }
}

void PassengerDialog::refreshPassengerInfo()
{
    if (m_refreshBusy || !isEnabled()) {
        return;
    }
    m_refreshBusy = true;
    setRefreshBusy(true);
    m_executor->post([query = m_query]() { query->getPassengerInfo(); });
}

void PassengerDialog::setRefreshBusy(bool busy)
{
    m_refreshBusy = busy;
    if (refreshPassengerPb != nullptr) {
        refreshPassengerPb->setEnabled(!busy);
        refreshPassengerPb->setText(busy ? tr("刷新中…") : tr("刷新"));
    }
}

void PassengerDialog::showRefreshError(const QString &reason)
{
    if (m_refreshErrorLabel == nullptr) {
        return;
    }
    m_refreshErrorLabel->setText(reason);
    m_refreshErrorLabel->setVisible(!reason.isEmpty());
    if (!reason.isEmpty() && QAccessible::isActive()) {
        QAccessibleEvent event(m_refreshErrorLabel, QAccessible::Alert);
        QAccessible::updateAccessibility(&event);
    }
}

void PassengerDialog::applyPassengerLists(const QList<core::Passenger> &selected,
                                          const QList<core::Passenger> &unselected)
{
    // 先记下用户手动排好的已选顺序；刷新回包只带来名单，不该把它覆盖成配置顺序。
    QList<core::Passenger> previousSelected;
    for (const QVariant &key : dListWidget->rightListKeys()) {
        previousSelected.append(key.value<core::Passenger>());
    }
    QList<core::Passenger> orderedSelected;
    for (const core::Passenger &p : previousSelected) {
        if (selected.contains(p) && !orderedSelected.contains(p)) {
            orderedSelected.append(p);
        }
    }
    for (const core::Passenger &p : selected) {
        if (!orderedSelected.contains(p)) {
            orderedSelected.append(p);
        }
    }
    clearPassenger();
    for (const core::Passenger &p : orderedSelected) {
        addSelectedPassenger(p);
    }
    for (const core::Passenger &p : unselected) {
        addUnSelectedPassenger(p);
    }
    setRefreshBusy(false);
    showRefreshError(QString());
    refreshHints();
}

void PassengerDialog::updateSelectedTips(int leftCount, int rightCount)
{
    QString tips = tr("已选%1/%2").arg(rightCount).arg(leftCount + rightCount);
    emit selectedTipsChanged(tips);
    syncSelection();
}

int PassengerDialog::candidateCount() const
{
    return static_cast<int>(dListWidget->leftListCount() + dListWidget->rightListCount());
}

void PassengerDialog::syncSelection()
{
    if (!m_selection) {
        return;
    }
    // 从列表条目的 KeyRole 直接读结构化身份写回模型：展示串只是给人看，
    // 不再从文本反解析"是谁"，同名成人/学生也不会被当成同一人。
    m_selection->setPassengers(PassengerKeys::rightListKeys(dListWidget));
    refreshHints();
}

void PassengerDialog::addSelectedPassenger(const core::Passenger &passenger)
{
    PassengerKeys::addRightItem(dListWidget, passenger.displayName(), passenger);
}

void PassengerDialog::addUnSelectedPassenger(const core::Passenger &passenger)
{
    PassengerKeys::addLeftItem(dListWidget, passenger.displayName(), passenger);
}

void PassengerDialog::clearPassenger()
{
    dListWidget->clearList();
}

void PassengerDialog::clearPassengerForced()
{
    dListWidget->clearListForced();
}

void PassengerDialog::enterGrabTicketMode()
{
    dListWidget->setDisableEdit();
    refreshPassengerPb->setEnabled(false);
    refreshPassengerPb->setToolTip(tr("抢票进行中已暂停刷新乘车人，停止抢票后可刷新"));
    if (m_lockHint != nullptr) {
        m_lockHint->show();
    }
    for (QRadioButton *rb : findChildren<QRadioButton *>()) {
        rb->setAttribute(Qt::WA_AlwaysShowToolTips, true);
        rb->setToolTip(tr("策略选项即时保存，当前修改将于下一轮生效（本轮已按快照冻结）"));
    }
}

void PassengerDialog::exitGrabTicketMode()
{
    dListWidget->setEnableEdit();
    // H4：解锁后按模型复核一次；模型已因会话切换清空但列表仍有旧条目时强制清空，
    // 不依赖 loginStateChanged 与 teardownSession 两个接收者的连接顺序。
    if (m_selection != nullptr && m_selection->passengers().isEmpty()
        && dListWidget->rightListCount() > 0) {
        clearPassengerForced();
    }
    refreshPassengerPb->setEnabled(true);
    refreshPassengerPb->setToolTip(tr("若左侧乘车人未显示请刷新一遍"));
    if (m_lockHint != nullptr) {
        m_lockHint->hide();
    }
    for (QRadioButton *rb : findChildren<QRadioButton *>()) {
        rb->setToolTip(QString());
    }
}
