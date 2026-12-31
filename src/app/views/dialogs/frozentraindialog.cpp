#include "app/views/dialogs/frozentraindialog.h"

#include <QHeaderView>
#include <QItemSelectionModel>
#include <QIcon>
#include <QLabel>
#include <QList>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include "net/contracts/ifrozentrainservice.h"
#include "net/transport/networkexecutor.h"

namespace {
const int kKeyRole = Qt::UserRole;
}

FrozenTrainDialog::FrozenTrainDialog(net::NetworkExecutor *executor, IFrozenTrainService *query,
                                     QWidget *parent)
    : QDialog(parent)
    , m_executor(executor)
    , m_query(query)
{
    setWindowTitle(tr("冻结车次"));
    setWindowIcon(QIcon(QStringLiteral(":/icon/images/ticket.ico")));
    setAccessibleName(tr("冻结车次管理对话框"));

    auto *vlayout = new QVBoxLayout(this);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("frozenTrainStatusLabel"));
    m_statusLabel->setAccessibleName(tr("冻结车次状态"));
    m_statusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    vlayout->addWidget(m_statusLabel);

    m_table = new QTableWidget(0, 4, this);
    m_table->setObjectName(QStringLiteral("frozenTrainTable"));
    m_table->setAccessibleName(tr("冻结车次列表"));
    m_table->setHorizontalHeaderLabels({tr("车次"), tr("出发站"), tr("到达站"), tr("剩余时间")});
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    vlayout->addWidget(m_table, 1);

    auto *btnLayout = new QHBoxLayout;
    m_unfreezeSelectedBtn = new QPushButton(tr("解除选中"), this);
    m_unfreezeSelectedBtn->setObjectName(QStringLiteral("unfreezeSelectedButton"));
    m_unfreezeSelectedBtn->setAccessibleName(tr("解除选中车次的冻结"));
    m_unfreezeSelectedBtn->setToolTip(tr("立即解除选中车次的冻结，使其可再次参与提交"));
    m_unfreezeSelectedBtn->setAutoDefault(false);
    m_unfreezeSelectedBtn->setDefault(false);
    m_unfreezeAllBtn = new QPushButton(tr("全部解冻"), this);
    m_unfreezeAllBtn->setObjectName(QStringLiteral("unfreezeAllButton"));
    m_unfreezeAllBtn->setAccessibleName(tr("解除全部车次的冻结"));
    m_unfreezeAllBtn->setAutoDefault(false);
    m_unfreezeAllBtn->setDefault(false);
    auto *refreshBtn = new QPushButton(tr("刷新"), this);
    refreshBtn->setObjectName(QStringLiteral("frozenTrainRefreshButton"));
    refreshBtn->setAccessibleName(tr("刷新冻结车次列表"));
    refreshBtn->setAutoDefault(false);
    refreshBtn->setDefault(false);
    auto *closeBtn = new QPushButton(tr("关闭"), this);
    closeBtn->setObjectName(QStringLiteral("frozenTrainCloseButton"));
    closeBtn->setAutoDefault(false);
    closeBtn->setDefault(true);

    btnLayout->addWidget(m_unfreezeSelectedBtn);
    btnLayout->addWidget(m_unfreezeAllBtn);
    btnLayout->addStretch();
    btnLayout->addWidget(refreshBtn);
    btnLayout->addWidget(closeBtn);
    vlayout->addLayout(btnLayout);
    setLayout(vlayout);

    connect(m_unfreezeSelectedBtn, &QPushButton::clicked, this, [this]() {
        const QList<core::TrainIdentifyKey> keys = selectedKeys();
        if (keys.isEmpty() || m_executor == nullptr || m_query == nullptr) {
            return;
        }
        m_executor->post([query = m_query, keys]() {
            query->removeFrozenTrains(keys);
        });
    });
    connect(m_unfreezeAllBtn, &QPushButton::clicked, this, [this]() {
        if (m_executor == nullptr || m_query == nullptr) {
            return;
        }
        m_executor->post([query = m_query]() {
            query->clearFrozenTrains();
        });
    });
    connect(refreshBtn, &QPushButton::clicked, this, &FrozenTrainDialog::refresh);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    connect(m_table, &QTableWidget::itemSelectionChanged,
            this, &FrozenTrainDialog::updateButtonStates);

    // 网络线程 emit，Qt 排队到本对话框所在 GUI 线程；对话框销毁时 Qt 自动断开连接。
    if (m_query != nullptr) {
        connect(m_query, &IFrozenTrainService::frozenTrainsUpdated,
                this, &FrozenTrainDialog::applySnapshot, Qt::QueuedConnection);
    }

    // 网络侧仅在车次集合变化时广播快照；本地 1s 节拍递减剩余秒数展示。
    m_countdownTimer = new QTimer(this);
    m_countdownTimer->setInterval(1000);
    connect(m_countdownTimer, &QTimer::timeout, this, &FrozenTrainDialog::tickLocalCountdown);

    applySnapshot({});
    setMinimumSize(520, 340);
    resize(620, 420);
}

QList<core::TrainIdentifyKey> FrozenTrainDialog::selectedKeys() const
{
    QList<core::TrainIdentifyKey> keys;
    QSet<int> seenRows;
    for (const QTableWidgetItem *item : m_table->selectedItems()) {
        if (item == nullptr || item->column() != 0 || seenRows.contains(item->row())) {
            continue;
        }
        seenRows.insert(item->row());
        const core::TrainIdentifyKey key =
            item->data(kKeyRole).value<core::TrainIdentifyKey>();
        if (!key.isEmpty() && !keys.contains(key)) {
            keys.append(key);
        }
    }
    return keys;
}

void FrozenTrainDialog::updateButtonStates()
{
    m_unfreezeSelectedBtn->setEnabled(!selectedKeys().isEmpty());
    m_unfreezeAllBtn->setEnabled(m_table->rowCount() > 0);
}

void FrozenTrainDialog::applySnapshot(const QMap<core::TrainIdentifyKey, int> &frozenTrains)
{
    // 快照到达时重填：记住当前选中的车次，重填后恢复选中；
    // 之后再由本地 1s 节拍递减剩余秒数（不整表重填，不会丢选中态）。
    const QList<core::TrainIdentifyKey> previouslySelected = selectedKeys();

    m_table->clearContents();
    m_table->setRowCount(static_cast<int>(frozenTrains.size()));
    int row = 0;
    for (auto it = frozenTrains.constBegin(); it != frozenTrains.constEnd(); ++it, ++row) {
        const core::TrainIdentifyKey &key = it.key();
        auto *codeItem = new QTableWidgetItem(key.trainCode());
        codeItem->setData(kKeyRole, QVariant::fromValue(key));
        auto *fromItem = new QTableWidgetItem(key.fromStationName());
        auto *toItem = new QTableWidgetItem(key.toStationName());
        auto *remainItem = new QTableWidgetItem(tr("%1 秒").arg(it.value()));
        remainItem->setData(Qt::UserRole, it.value());
        for (QTableWidgetItem *item : {codeItem, fromItem, toItem, remainItem}) {
            item->setTextAlignment(Qt::AlignCenter);
        }
        m_table->setItem(row, 0, codeItem);
        m_table->setItem(row, 1, fromItem);
        m_table->setItem(row, 2, toItem);
        m_table->setItem(row, 3, remainItem);
        if (previouslySelected.contains(key) && m_table->selectionModel() != nullptr) {
            m_table->selectionModel()->select(
                m_table->model()->index(row, 0),
                QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }

    if (frozenTrains.isEmpty()) {
        m_statusLabel->setText(tr("当前没有冻结车次"));
        if (m_countdownTimer != nullptr) {
            m_countdownTimer->stop();
        }
    } else {
        m_statusLabel->setText(tr("当前共 %1 趟冻结车次，倒计时结束后自动解除").arg(frozenTrains.size()));
        if (m_countdownTimer != nullptr && !m_countdownTimer->isActive()) {
            m_countdownTimer->start();
        }
    }
    updateButtonStates();
}

void FrozenTrainDialog::tickLocalCountdown()
{
    if (m_table == nullptr || m_table->rowCount() == 0) {
        if (m_countdownTimer != nullptr) {
            m_countdownTimer->stop();
        }
        return;
    }
    // 展示层每秒减一，最低停在 1 秒；正式解除由网络侧到期广播驱动。
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *item = m_table->item(row, 3);
        if (item == nullptr) {
            continue;
        }
        // 剩余秒数存 Qt::UserRole，显示文本只用于展示，不再按空格切 "N 秒" 反推。
        bool ok = false;
        const int seconds = item->data(Qt::UserRole).toInt(&ok);
        if (ok && seconds > 1) {
            item->setData(Qt::UserRole, seconds - 1);
            item->setText(tr("%1 秒").arg(seconds - 1));
        }
    }
}

void FrozenTrainDialog::refresh()
{
    if (m_executor == nullptr || m_query == nullptr) {
        return;
    }
    m_executor->post([query = m_query]() {
        query->requestFrozenTrainSnapshot();
    });
}

void FrozenTrainDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refresh();
}
