#include "app/presentation/traintablecontroller.h"

#include "app/views/delegates/buttondelegate.h"
#include "app/views/delegates/icondelegate.h"
#include "app/views/traintablecolumn.h"
#include "app/views/widgets/selectionpanel.h"
#include "app/views/widgets/traintablewidget.h"
#include "app/views/dialogs/trainnodialog.h"
#include "core/selection/train_row.h"
#include "core/domain/train_description.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/config/configdata.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/log/log_bus.h"

#include <QAction>
#include <QBrush>
#include <QColor>
#include <QCursor>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QMenu>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace app {

TrainTableController::TrainTableController(SelectionPanel *selection, ConfigData *config, core::LogBus *log, QObject *parent)
    : QObject(parent), m_selection(selection), m_config(config), m_log(log)
{
    // 容器由控制器持有并交给布局；视图是容器的子对象，析构由 Qt 父子树负责。
    m_viewHost = new QWidget;
    QVBoxLayout *viewLayout = new QVBoxLayout(m_viewHost);
    viewLayout->setContentsMargins(0, 0, 0, 0);
    m_view = new QTableView(m_viewHost);
    viewLayout->addWidget(m_view);
    m_model = new QStandardItemModel(m_view);
    m_view->verticalHeader()->setDefaultSectionSize(20);
    m_view->resize(m_view->sizeHint());

    const QStringList trainTableColumnDesc = { "车次", "出发站", "到达站", "出发时间",
                                               "到达时间", "用时", "商务/特等", "优一等座",
                                               "一等座", "二等座", "高级软卧", "软卧/动卧",
                                               "硬卧", "软座", "硬座", "无座",
                                               "其他", "备注" };
    Q_ASSERT(trainTableColumnDesc.size() == ETRAINTABLECOLUMNENDTOTAL);
    m_model->setHorizontalHeaderLabels(trainTableColumnDesc);

    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setSortingEnabled(true);
    m_view->verticalHeader()->hide();
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

    createRightMenu();
    connect(m_view, &QTableView::customContextMenuRequested, this, [this]() {
        if (m_model->rowCount()) {
            m_rightMenu->exec(QCursor::pos());
        }
    });

    m_view->setModel(m_model);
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

    // “已选车次”下拉列表和表格同一批数据；抢票中不碰它，避免拖慢抢票。
    TrainNoDialog *trainNoDialog = m_selection != nullptr ? m_selection->trainNoDialog() : nullptr;
    if (trainNoDialog != nullptr) {
        for (const core::TrainRow &row : result.rows) {
            if (row.listable) {
                // 键与展示文本都由 core 生成：下拉列表里的车次与算法看到的
                // 车次是同一个标识，不会再出现"勾了但算法看不见"。
                trainNoDialog->addTrain(row.choice());
            }
        }
        trainNoDialog->addTrainFinish();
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
            const QModelIndex index = m_model->index(i, j);
            const QVariant data = index.data(role);
            if (data.isValid()) {
                const QString text = data.toString();
                if (text != '0' && text != _("--")) {
                    m_model->setData(index, text, Qt::DisplayRole);
                    if (showPrice) {
                        m_model->setData(index, orange, Qt::ForegroundRole);
                    } else {
                        const int type = index.data(Qt::UserRole).toInt();
                        TrainTableWidget::applySeatColor(text, m_model, index, CANCANDIDATE(type));
                    }
                } else {
                    m_model->setData(index, "--", Qt::DisplayRole);
                    m_model->setData(index, black, Qt::ForegroundRole);
                }
            } else {
                m_model->setData(index, "--", Qt::DisplayRole);
                m_model->setData(index, black, Qt::ForegroundRole);
            }
        }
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
        m_selection->trainNoDialog()->addSelectedTrainAll();
    });
    connect(unSelectAll, &QAction::triggered, this, [this]() {
        m_selection->trainNoDialog()->clearSelectedTrain();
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
            m_selection->trainNoDialog()->addSelectedTrain(label);
        } else {
            m_selection->trainNoDialog()->removeSelectedTrain(label);
        }
    }
}

void TrainTableController::addTrainFromRemark(const QModelIndex &index)
{
    if (!index.isValid()) {
        return;
    }
    m_selection->trainNoDialog()->addSelectedTrain(
        core::trainLabel(index.data(RemarkTrainCodeRole).toString(),
                         index.data(RemarkFromStationRole).toString(),
                         index.data(RemarkToStationRole).toString()));
}

} // namespace app
