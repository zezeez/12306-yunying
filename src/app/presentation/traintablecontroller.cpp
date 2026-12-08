#include "app/presentation/traintablecontroller.h"

#include "app/views/delegates/buttondelegate.h"
#include "app/views/delegates/icondelegate.h"
#include "app/views/traintablecolumn.h"
#include "app/views/widgets/selectionpanel.h"
#include "app/views/widgets/traintablewidget.h"
#include "core/selection/train_row.h"
#include "core/domain/train_description.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/config/configdata.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/log/log_bus.h"

#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QCursor>
#include <QEvent>
#include <QFont>
#include <QHeaderView>
#include <QIcon>
#include <QItemSelectionModel>
#include <QLabel>
#include <QMenu>
#include <QSet>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyle>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "app/state/selectionmodel.h"

namespace app {

TrainTableController::TrainTableController(SelectionPanel *selection, const ConfigData *config, core::LogBus *log, QObject *parent)
    : QObject(parent), m_selection(selection), m_config(config), m_log(log)
{
    // 容器由控制器持有并交给布局；视图是容器的子对象，析构由 Qt 父子树负责。
    m_viewHost = new QWidget;
    QVBoxLayout *viewLayout = new QVBoxLayout(m_viewHost);
    viewLayout->setContentsMargins(0, 0, 0, 0);
    m_view = new QTableView(m_viewHost);
    viewLayout->addWidget(m_view);
    m_model = new QStandardItemModel(m_view);
    m_view->verticalHeader()->setDefaultSectionSize(30);
    m_view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    QFont tableFont = m_view->font();
    tableFont.setPointSizeF(qMax(9.5, tableFont.pointSizeF()));
    m_view->setFont(tableFont);
    m_view->resize(m_view->sizeHint());

    const QStringList trainTableColumnDesc = { "车次", "出发站", "到达站", "出发时间",
                                               "到达时间", "用时", "商务/特等", "优一等座",
                                               "一等座", "二等座", "高级软卧", "软卧/动卧",
                                               "硬卧", "软座", "硬座", "无座",
                                               "其他", "余票摘要", "备注" };
    Q_ASSERT(trainTableColumnDesc.size() == ETRAINTABLECOLUMNENDTOTAL);
    m_model->setHorizontalHeaderLabels(trainTableColumnDesc);

    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setSortingEnabled(true);
    m_view->setAlternatingRowColors(true);
    m_view->setShowGrid(false);
    m_view->setTextElideMode(Qt::ElideRight);
    m_view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_view->verticalHeader()->hide();
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    QHeaderView *header = m_view->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setMinimumSectionSize(48);
    header->setDefaultAlignment(Qt::AlignCenter);
    header->setMinimumHeight(36);
    header->setHighlightSections(false);
    header->setStretchLastSection(false);

    m_view->setModel(m_model);
    // 默认精简列：保留最常比较的席别，其余在“显示全部席别列”里展开。
    setDetailMode(false);
    applyColumnWidths();

    // 空状态覆盖层：未查询 / 查询中 / 无结果不再都表现成一张白表。
    m_emptyLabel = new QLabel(m_view->viewport());
    m_emptyLabel->setObjectName(QStringLiteral("tableEmptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_emptyLabel->hide();
    m_view->viewport()->installEventFilter(this);
    setPlaceholder(tr("输入出发站和到达站后点击查询"));

    // 选择区变化时同步行内标记，让“已加入抢票清单”在表格里也看得见。
    if (m_selection != nullptr && m_selection->selection() != nullptr) {
        connect(m_selection->selection(), &SelectionModel::trainsChanged,
                this, &TrainTableController::refreshSelectedRows);
    }

    createRightMenu();
    connect(m_view, &QTableView::customContextMenuRequested, this, [this]() {
        if (m_model->rowCount()) {
            m_rightMenu->exec(QCursor::pos());
        }
    });
    // 双击整行加入/取消，省去逐行找“加入”按钮。
    connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
        if (index.isValid()) {
            toggleTrainAtRow(index.row());
        }
    });

    // 行数据翻译与角色写入仍由 TrainTableWidget 负责，这里只持有它。
    m_writer = new TrainTableWidget(m_view, this);

    IconDelegate *iconDelegate = new IconDelegate(m_view);
    m_view->setItemDelegate(iconDelegate);
    // 备注列的代理优先于全局代理，只覆盖这一列。
    m_remarkDelegate = new ButtonDelegate(m_view, m_view);
    m_view->setItemDelegateForColumn(EREMARKCOL, m_remarkDelegate);
    m_view->viewport()->setMouseTracking(true); // 让按钮的悬停态生效
    connect(m_remarkDelegate, &ButtonDelegate::clicked, this, &TrainTableController::addTrainFromRemark);
    m_view->setWordWrap(false);
}

void TrainTableController::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

TrainTableController::~TrainTableController() = default;

QWidget *TrainTableController::viewHost() const
{
    return m_viewHost;
}

QTableView *TrainTableController::view() const
{
    return m_view;
}

void TrainTableController::showRows(const core::TrainRowResult &result)
{
    // 表格行数据与角色写入都交给 TrainTableWidget；这里只做转发，
    // 保证“渲染入口”只有一个。
    m_writer->showRows(result);
}

void TrainTableController::clearRows()
{
    m_model->removeRows(0, m_model->rowCount());
    updateEmptyState();
}

void TrainTableController::setFlowActive(bool active)
{
    m_flowActive = active;
    if (m_remarkDelegate != nullptr) {
        m_remarkDelegate->setButtonsEnabled(!active);
    }
    m_view->setContextMenuPolicy(active ? Qt::NoContextMenu : Qt::CustomContextMenu);
}

bool TrainTableController::canAddNewTrain(const QString &trainTime) const
{
    if (m_config == nullptr || !m_config->grabSetting.acceptNewTrain) {
        return false;
    }
    const QStringList hourMinStr = trainTime.split(':');
    if (!hourMinStr.isEmpty()) {
        const int hour = hourMinStr[0].toInt();
        if (hour >= m_config->grabSetting.newTrainStartHour &&
            hour <= m_config->grabSetting.newTrainEndHour) {
            return true;
        }
    }
    return false;
}

void TrainTableController::present(const core::TicketQueryResult &queryResult)
{
    if (m_config == nullptr) {
        return;
    }
    const UserConfig &uc = (*m_config).getUserConfig();

    core::TrainRowRequest request;
    // 空向量 = 全部显示；provider 没接线时不再把表格过滤成空表。
    request.types = core::TrainTypeFilter::fromVisibilityVector(m_showTypes ? m_showTypes()
                                                                         : QVector<bool>());
    request.startHour = (*m_config).generalSetting.startTimeRange1;
    request.endHour = (*m_config).generalSetting.startTimeRange2;
    request.showPrice = m_showPriceProvider ? m_showPriceProvider() : false;
    request.filterSameCityStation = (*m_config).generalSetting.filterSameCityStation;
    request.fromStationName = uc.staFromName;
    request.toStationName = uc.staToName;
    // 抢票中不做跨天历时、票价与"已选车次"下拉的计算（会拖慢抢票），
    // 也不需要可预订车次的汇总；这些判断属于界面策略，core 只认"这次要不要"。
    const bool grabbing = m_grabActive ? m_grabActive() : false;
    request.wantExtras = !grabbing && !m_flowActive;
    request.wantBookableCount = !grabbing;

    const core::TrainRowResult result =
        core::TrainRowBuilder::build(queryResult.trains, queryResult.stationMap, request);
    showRows(result);
    setPlaceholder(result.rows.empty() && result.invalidRows.empty()
                       ? tr("该区间暂无车次，试试相邻日期或车站")
                       : QString());

    // “可选车次”与表格同一批数据；抢票中不碰它，避免拖慢抢票。
    // 只写选择模型，不再直接操作具体对话框的字段。
    if (m_selection != nullptr) {
        QList<core::TrainChoice> choices;
        for (const core::TrainRow &row : result.rows) {
            if (row.listable) {
                choices.append(row.choice());
            }
        }
        m_selection->addTrains(choices);
        m_selection->finishAddingTrains();
    }

    if (!request.wantExtras) {
        return;
    }
    if (result.shownCount == result.totalCount) {
        postLog(_("%1->%2(%3) 共查询到 %4 趟车次, 可预订 %5 趟车次")
                            .arg(uc.staFromName, uc.staToName, uc.tourDate)
                            .arg(result.totalCount)
                            .arg(result.bookableCount));
    } else {
        postLog(_("%1->%2(%3) 共查询到 %4 趟车次, 已过滤 %5 趟车次, 可预订 %6 趟车次")
                            .arg(uc.staFromName, uc.staToName, uc.tourDate)
                            .arg(result.totalCount)
                            .arg(result.totalCount - result.shownCount)
                            .arg(result.bookableCount));
    }
}

void TrainTableController::setShowTypesProvider(std::function<QVector<bool>()> provider)
{
    m_showTypes = std::move(provider);
}

void TrainTableController::setGrabActiveChecker(std::function<bool()> checker)
{
    m_grabActive = std::move(checker);
}

void TrainTableController::applyShowType(bool showPrice)
{
    const int rowCount = m_model->rowCount();
    const QBrush orange = QBrush(QColor(238, 118, 33));
    const QBrush black = QBrush(QColor(0, 0, 0));
    // 价格写在 ToolTip、余票写在 WhatsThis：两个角色互为备份，
    // 切换显示模式时不需要重新查询。
    const int role = showPrice ? Qt::ToolTipRole : Qt::WhatsThisRole;

    for (int i = 0; i < rowCount; i++) {
        for (int j = ESPECIALSEATCOL; j < EREMARKCOL; j++) {
            // 余票摘要是从席别状态推导出来的概览，不参与"余票/票价"切换。
            if (j == ESEATSUMMARYCOL) {
                continue;
            }
            const QModelIndex index = m_model->index(i, j);
            const QVariant data = index.data(role);
            if (data.isValid()) {
                const QString text = data.toString();
                if (text != '0' && text != _("--")) {
                    m_model->setData(index, text, Qt::DisplayRole);
                    m_model->setData(index, trainSeatSortKey(text), ETRAINTABLESORTROLE);
                    if (showPrice) {
                        m_model->setData(index, orange, Qt::ForegroundRole);
                    } else {
                        const int type = index.data(Qt::UserRole).toInt();
                        TrainTableWidget::applySeatColor(text, m_model, index, CANCANDIDATE(type));
                    }
                } else {
                    m_model->setData(index, "--", Qt::DisplayRole);
                    m_model->setData(index, trainSeatSortKey(_("--")), ETRAINTABLESORTROLE);
                    m_model->setData(index, black, Qt::ForegroundRole);
                }
            } else {
                m_model->setData(index, "--", Qt::DisplayRole);
                m_model->setData(index, trainSeatSortKey(_("--")), ETRAINTABLESORTROLE);
                m_model->setData(index, black, Qt::ForegroundRole);
            }
        }
    }
}

void TrainTableController::setDetailMode(bool detail)
{
    m_detailMode = detail;
    // 精简模式只隐藏“决策时很少比较”的席别列；模型列序不变，
    // 因此 ButtonDelegate、价格档位和停靠站查询都不受影响。
    const QList<int> compactHidden = {ESPECIALSEATCOL, EPRIFIRSTPRISEATCOL,
                                      EADVSOFTCROUCHCOL, ESOFTSEATCOL};
    for (int column : compactHidden) {
        m_view->setColumnHidden(column, !detail);
    }
    // 精简模式展示摘要列；完整模式已经有全部席别列，摘要反而重复。
    m_view->setColumnHidden(ESEATSUMMARYCOL, detail);
    applyColumnWidths();
}

void TrainTableController::applyColumnWidths()
{
    QHeaderView *header = m_view->horizontalHeader();
    if (header == nullptr) {
        return;
    }
    // 关键列给固定、可预期的宽度；席别列紧凑且居中；只有备注列吸收剩余空间。
    // 窗口窄于总宽时出现横向滚动，而不是把 18 列一起压扁。
    const int compactWidth = 78;
    const int seatWidth = 76;
    for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
        header->setSectionResizeMode(column, QHeaderView::Interactive);
    }
    header->resizeSection(ETRAINNOCOL, 82);
    header->resizeSection(EFROMSTATIONCOL, 96);
    header->resizeSection(ETOSTATIONCOL, 96);
    header->resizeSection(ESTARTTIMECOL, 78);
    header->resizeSection(EARRIVETIMECOL, 78);
    header->resizeSection(EUSEDTIMECOL, compactWidth);
    for (int column = ESPECIALSEATCOL; column < EREMARKCOL; ++column) {
        if (column != ESEATSUMMARYCOL) {
            header->resizeSection(column, seatWidth);
        }
    }
    // 摘要要能一眼扫完，给足宽度并用 tooltip 展示全文。
    header->resizeSection(ESEATSUMMARYCOL, m_detailMode ? 0 : 220);
    header->resizeSection(EREMARKCOL, 96);
    header->setSectionResizeMode(EREMARKCOL, QHeaderView::Stretch);
}

void TrainTableController::setPlaceholder(const QString &text)
{
    m_placeholder = text;
    m_hasError = false;
    updateEmptyState();
}

void TrainTableController::setQueryError(const QString &message)
{
    clearRows();
    m_placeholder = message.isEmpty() ? tr("查询失败，请稍后重试") : message;
    m_hasError = true;
    updateEmptyState();
}

void TrainTableController::setQueryPending()
{
    clearRows();
    setPlaceholder(tr("正在查询…"));
}

void TrainTableController::updateEmptyState()
{
    if (m_emptyLabel == nullptr) {
        return;
    }
    const bool empty = m_model == nullptr || m_model->rowCount() == 0;
    m_emptyLabel->setText(m_placeholder);
    if (m_emptyLabel->property("error").toBool() != m_hasError) {
        m_emptyLabel->setProperty("error", m_hasError);
        m_emptyLabel->style()->unpolish(m_emptyLabel);
        m_emptyLabel->style()->polish(m_emptyLabel);
    }
    m_emptyLabel->setGeometry(m_view->viewport()->rect());
    m_emptyLabel->setVisible(empty && !m_placeholder.isEmpty());
    if (m_emptyLabel->isVisible()) {
        m_emptyLabel->raise();
    }
}

bool TrainTableController::eventFilter(QObject *watched, QEvent *event)
{
    if (m_view != nullptr && watched == m_view->viewport()
        && event->type() == QEvent::Resize && m_emptyLabel != nullptr) {
        m_emptyLabel->setGeometry(m_view->viewport()->rect());
    }
    return QObject::eventFilter(watched, event);
}

void TrainTableController::refreshSelectedRows()
{
    if (m_model == nullptr || m_selection == nullptr) {
        return;
    }
    const QSet<core::TrainIdentifyKey> &selected = m_selection->trainSet();
    const QIcon checkIcon = QApplication::style()->standardIcon(QStyle::SP_DialogApplyButton);
    const QBrush selectedBrush(QColor(232, 242, 252));
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QStandardItem *train = m_model->item(row, ETRAINNOCOL);
        const QStandardItem *from = m_model->item(row, EFROMSTATIONCOL);
        const QStandardItem *to = m_model->item(row, ETOSTATIONCOL);
        if (train == nullptr || from == nullptr || to == nullptr) {
            continue;
        }
        const core::TrainIdentifyKey key =
            core::trainLabel(train->text(), from->text(), to->text());
        const bool isSelected = selected.contains(key);
        for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
            const QModelIndex index = m_model->index(row, column);
            m_model->setData(index, isSelected ? QVariant(selectedBrush) : QVariant(),
                             Qt::BackgroundRole);
        }
        m_model->setData(m_model->index(row, ETRAINNOCOL),
                         isSelected ? QVariant(checkIcon) : QVariant(),
                         Qt::DecorationRole);
    }
}

void TrainTableController::toggleTrainAtRow(int row)
{
    if (row < 0 || m_selection == nullptr) {
        return;
    }
    const QStandardItem *train = m_model->item(row, ETRAINNOCOL);
    const QStandardItem *from = m_model->item(row, EFROMSTATIONCOL);
    const QStandardItem *to = m_model->item(row, ETOSTATIONCOL);
    if (train == nullptr || from == nullptr || to == nullptr) {
        return;
    }
    const core::TrainIdentifyKey key =
        core::trainLabel(train->text(), from->text(), to->text());
    if (m_selection->trainSet().contains(key)) {
        m_selection->unselectTrain(key);
    } else {
        m_selection->selectTrain(key);
    }
}

void TrainTableController::createRightMenu()
{
    // 菜单挂在控制器下，析构时随 QObject 父子树回收，不再泄漏。
    m_rightMenu = new QMenu(viewHost());
    QAction *select = new QAction(tr("选中车次"), this);
    QAction *unSelect = new QAction(tr("取消选中车次"), this);
    QAction *selectAll = new QAction(tr("选中所有车次"), this);
    QAction *unSelectAll = new QAction(tr("取消选中所有车次"), this);
    QAction *showStopStation = new QAction(tr("显示停靠站信息"), this);

    connect(select, &QAction::triggered, this, [this]() { selectRows(true); });
    connect(unSelect, &QAction::triggered, this, [this]() { selectRows(false); });
    connect(selectAll, &QAction::triggered, this, [this]() {
        m_selection->selectAllTrains();
    });
    connect(unSelectAll, &QAction::triggered, this, [this]() {
        m_selection->clearSelectedTrains();
    });
    connect(showStopStation, &QAction::triggered, this, &TrainTableController::stopStationRequested);

    m_rightMenu->addAction(select);
    m_rightMenu->addAction(unSelect);
    m_rightMenu->addAction(selectAll);
    m_rightMenu->addAction(unSelectAll);
    m_rightMenu->addAction(showStopStation);
}

QStringList TrainTableController::selectedStopStationArgs() const
{
    const QItemSelectionModel *selection = m_view->selectionModel();
    const QModelIndexList indexes = selection != nullptr ? selection->selectedRows() : QModelIndexList();
    if (indexes.isEmpty()) {
        return {};
    }

    const auto *model = dynamic_cast<const QStandardItemModel *>(indexes[0].model());
    if (model == nullptr) {
        return {};
    }

    QStringList args;
    const QList<int> columns = {ETRAINNOCOL, EFROMSTATIONCOL, ETOSTATIONCOL};
    for (int column : columns) {
        const QStandardItem *item = model->item(indexes[0].row(), column);
        if (item == nullptr) {
            return {};
        }
        const QString data = item->data(Qt::UserRole).toString();
        if (data.isEmpty()) {
            return {};
        }
        args.push_back(data);
    }
    return args;
}

void TrainTableController::selectRows(bool add)
{
    const QModelIndexList indexList = m_view->selectionModel()->selectedRows();
    for (const QModelIndex &index : indexList) {
        const QStandardItemModel *itemModel = static_cast<const QStandardItemModel *>(index.model());
        const QStandardItem *item = itemModel->item(index.row(), 0);
        const QStandardItem *item1 = itemModel->item(index.row(), 1);
        const QStandardItem *item2 = itemModel->item(index.row(), 2);
        if (item == nullptr || item1 == nullptr || item2 == nullptr) {
            continue;
        }
        const core::TrainIdentifyKey label = core::trainLabel(item->text(), item1->text(), item2->text());
        if (add) {
            m_selection->selectTrain(label);
        } else {
            m_selection->unselectTrain(label);
        }
    }
}

void TrainTableController::addTrainFromRemark(const QModelIndex &index)
{
    if (!index.isValid()) {
        return;
    }
    m_selection->selectTrain(
        core::trainLabel(index.data(RemarkTrainCodeRole).toString(),
                         index.data(RemarkFromStationRole).toString(),
                         index.data(RemarkToStationRole).toString()));
}

} // namespace app
