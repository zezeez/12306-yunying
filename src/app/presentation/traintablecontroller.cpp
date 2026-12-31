#include "app/presentation/traintablecontroller.h"

#include "app/views/delegates/buttondelegate.h"
#include "app/views/delegates/icondelegate.h"
#include "app/views/traintablecolumn.h"
#include "app/views/widgets/selectionpanel.h"
#include "app/views/widgets/traintablewidget.h"
#include "app/services/theme.h"
#include "core/selection/train_row.h"
#include "core/domain/train_description.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/config/configdata.h"
#include "core/domain/literals.h"
#include "core/domain/train_description.h"
#include "core/log/log_bus.h"

#include <algorithm>

#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QChar>
#include <QColor>
#include <QCursor>
#include <QEvent>
#include <QFont>
#include <QHeaderView>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QPoint>
#include <QScrollBar>
#include <QLabel>
#include <QMenu>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyle>
#include <QStringView>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "app/state/selectionmodel.h"

namespace app {

namespace {
// P0-2：精简模式的席别信息全部由摘要列承载（含票价的 priceMode），
// 因此只保留"其他"列可见——它携带车种位，表头筛选与余票/票价切换都读这一列，
// 不能隐藏。其余席别列在精简模式全部收起，固定宽度从 1136px 降到约 660px。
QList<int> compactHiddenColumns()
{
    return {ESPECIALSEATCOL, EPRIFIRSTPRISEATCOL, EFIRSTPRISEATCOL,
            ESECONDPRISEATCOL, EADVSOFTCROUCHCOL, ESOFTCROUCHCOL,
            EHARDCROUCHCOL, ESOFTSEATCOL, EHARDSEATCOL, ENOSEATCOL};
}
} // namespace

TrainTableController::TrainTableController(SelectionPanel *selection, const ConfigData *config, core::LogBus *log, QObject *parent)
    : QObject(parent), m_selection(selection), m_config(config), m_log(log)
{
    // 容器由控制器持有并交给布局；视图是容器的子对象，析构由 Qt 父子树负责。
    m_viewHost = new QWidget;
    QVBoxLayout *viewLayout = new QVBoxLayout(m_viewHost);
    viewLayout->setContentsMargins(0, 0, 0, 0);
    m_view = new QTableView(m_viewHost);
    viewLayout->addWidget(m_view);
    // P0-2：常驻操作提示。此前"单击高亮/双击加入"的区别没有任何可见说明，
    // 精简模式又收起了席别列，更需要一句话告诉用户怎么把车次加入清单。
    m_hintLabel = new QLabel(tr("双击行或按空格加入/取消抢票清单 · 单击仅高亮当前行 · 右键可批量选中"), m_viewHost);
    m_hintLabel->setObjectName(QStringLiteral("tableHint"));
    m_hintLabel->setWordWrap(true);
    viewLayout->addWidget(m_hintLabel);
    m_model = new QStandardItemModel(m_view);
    m_view->verticalHeader()->setDefaultSectionSize(30);
    m_view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    QFont tableFont = m_view->font();
    tableFont.setPointSizeF(qMax(9.5, tableFont.pointSizeF()));
    m_view->setFont(tableFont);
    m_view->resize(m_view->sizeHint());

    // 表头文案走 tr()：切换语言时不能直接把中文列名写死在模型里。
    const QStringList trainTableColumnDesc = {
        tr("车次"), tr("出发站"), tr("到达站"), tr("出发时间"), tr("到达时间"),
        tr("用时"), tr("商务/特等"), tr("优一等座"), tr("一等座"), tr("二等座"),
        tr("高级软卧"), tr("软卧/动卧"), tr("硬卧"), tr("软座"), tr("硬座"),
        tr("无座"), tr("其他"), tr("余票摘要"), tr("备注")};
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
    // M12：首轮查询默认按出发时间升序，保持与 12306 时刻顺序一致，
    // 不再按「车次」字典序把 G1/G10/G100 排在 G2 前。
    m_view->sortByColumn(ESTARTTIMECOL, Qt::AscendingOrder);
    // 默认精简列：保留最常比较的席别，其余在“显示全部席别列”里展开。
    setDetailMode(false);
    applyColumnWidths();

    // 空状态覆盖层：未查询 / 查询中 / 无结果不再都表现成一张白表。
    m_emptyLabel = new QLabel(m_view->viewport());
    m_emptyLabel->setObjectName(QStringLiteral("tableEmptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    // 默认对鼠标透明；带“调整筛选”链接的占位由 updateEmptyState 改回可交互。
    connect(m_emptyLabel, &QLabel::linkActivated, this, [this](const QString &link) {
        if (link == QLatin1String("adjustFilter")) {
            emit filterAdjustRequested();
        }
    });
    m_emptyLabel->hide();
    // H5：键盘事件可能落在 viewport（QAbstractScrollArea 的焦点代理）或 m_view 本身，
    // 两处都装过滤器，并在 eventFilter 中同时接受两种 watched。
    m_view->viewport()->installEventFilter(this);
    m_view->installEventFilter(this);
    setPlaceholder(tr("输入出发站和到达站后点击查询"));

    // 选择区变化时同步行内标记，让“已加入抢票清单”在表格里也看得见。
    if (m_selection != nullptr && m_selection->selection() != nullptr) {
        connect(m_selection->selection(), &SelectionModel::trainsChanged,
                this, &TrainTableController::refreshSelectedRows);
    }

    createRightMenu();
    // UI-2：右键先按点击位置定位并选中该行；若点击行已在多选集合内则保留多选，
    // 否则切换为当前行，避免批量操作作用到此前高亮的行。
    connect(m_view, &QTableView::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                const QModelIndex index = m_view->indexAt(pos);
                if (!index.isValid()) {
                    return;
                }
                QItemSelectionModel *selection = m_view->selectionModel();
                if (selection != nullptr && !selection->isSelected(index)) {
                    m_view->setCurrentIndex(index);
                    selection->select(index,
                                      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                }
                m_rightMenu->exec(m_view->viewport()->mapToGlobal(pos));
            });
    // 双击整行加入/取消，省去逐行找“加入”按钮。
    connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
        // 备注列有"加入"按钮：双击它时不能再被整行切换反向取消。
        if (index.isValid() && index.column() != EREMARKCOL) {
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
    // H7：主题切换时重刷表格色板与已选行高亮色。
    connect(&app::theme::Notifier::instance(), &app::theme::Notifier::darkChanged, this,
            [this](bool dark) {
                if (m_writer != nullptr) {
                    m_writer->applyPalette(dark);
                }
                m_hasAppliedSelection = false;
                refreshSelectedRows();
            });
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
    // M13：刷新前记录当前行身份与滚动位置；刷新重排后按车次稳定键恢复，
    // 绝不让高亮行静默跟到另一趟车（空格/回车会切错车次）。
    const core::TrainIdentifyKey currentKey = rowKey(m_view->currentIndex().row());
    const int scrollValue = m_view->verticalScrollBar() != nullptr
        ? m_view->verticalScrollBar()->value() : 0;
    // 表格行数据与角色写入都交给 TrainTableWidget；这里只做转发，
    // 保证"渲染入口"只有一个。writer 返回本轮是否真正改写了行：
    // 整表未变时行序保持上一轮排序结果，跳过排序省掉每轮 O(N log N) 比较。
    const bool rowsChanged = m_writer->showRows(
        result, m_showPriceProvider ? m_showPriceProvider() : false);
    if (rowsChanged) {
        // QStandardItemModel 不会给覆盖的行自动重排：行重写后按表头箭头再排一次，
        // 避免"表头箭头还在、行序却回到服务端顺序"。用户直接点表头改排序时 Qt
        // 自身会重排，不依赖这里。
        QHeaderView *header = m_view->horizontalHeader();
        const int sortColumn = header != nullptr ? header->sortIndicatorSection() : -1;
        const Qt::SortOrder sortOrder = header != nullptr ? header->sortIndicatorOrder()
                                                          : Qt::AscendingOrder;
        if (header != nullptr && sortColumn >= 0 && sortColumn < ETRAINTABLECOLUMNENDTOTAL) {
            m_view->sortByColumn(sortColumn, sortOrder);
        }
    }
    // 表格行是整体重建的：showRows 会把每列的 QStandardItem 换成新对象，
    // 旧 item 上的"勾"(DecorationRole)和浅蓝底(BackgroundRole)随之丢失。
    // 刷新只更新已知车次(knownTrains)，选中集合(trainSet)没变，不会再发
    // trainsChanged，必须在这里按最新行内容重新应用一次选中标记。
    refreshSelectedRows();
    if (currentKey.isEmpty()) {
        return;
    }
    int restoredRow = -1;
    for (int row = 0; row < m_model->rowCount(); ++row) {
        if (rowKey(row) == currentKey) {
            restoredRow = row;
            break;
        }
    }
    if (restoredRow >= 0) {
        m_view->setCurrentIndex(m_model->index(restoredRow, ETRAINNOCOL));
        if (m_view->verticalScrollBar() != nullptr) {
            m_view->verticalScrollBar()->setValue(scrollValue);
        }
    } else {
        // 原车次本轮已消失：清除选中，不把高亮错误转移给另一趟车。
        m_view->clearSelection();
        m_view->setCurrentIndex(QModelIndex());
    }
}

core::TrainIdentifyKey TrainTableController::rowKey(int row) const
{
    if (m_model == nullptr || row < 0 || row >= m_model->rowCount()) {
        return core::TrainIdentifyKey();
    }
    const QStandardItem *train = m_model->item(row, ETRAINNOCOL);
    const QStandardItem *from = m_model->item(row, EFROMSTATIONCOL);
    const QStandardItem *to = m_model->item(row, ETOSTATIONCOL);
    if (train == nullptr || from == nullptr || to == nullptr) {
        return core::TrainIdentifyKey();
    }
    return core::trainLabel(train->text(), from->text(), to->text());
}

bool TrainTableController::isRowBookable(int row) const
{
    if (m_model == nullptr || row < 0 || row >= m_model->rowCount()) {
        return false;
    }
    // M15：运行图调整行用 kInvalidRowSortKey 沉底，不能加入抢票清单。
    return m_model->data(m_model->index(row, ETRAINNOCOL), ETRAINTABLESORTROLE).toLongLong()
        != kInvalidRowSortKey;
}

void TrainTableController::clearRows()
{
    m_model->removeRows(0, m_model->rowCount());
    // 行已清空：让下一次 refreshSelectedRows 无条件重算，避免旧缓存让它跳过。
    m_hasAppliedSelection = false;
    // 同步重置 writer 的行缓存，否则下一轮行数未增长时会误判"item 已存在"，
    // 跳过补建导致表格空白（模型行已被 removeRows 删除）。
    if (m_writer != nullptr) {
        m_writer->reset();
    }
    updateEmptyState();
}

void TrainTableController::setFlowActive(bool active)
{
    m_flowActive = active;
    if (m_remarkDelegate != nullptr) {
        m_remarkDelegate->setButtonsEnabled(!active);
    }
    m_view->setContextMenuPolicy(active ? Qt::NoContextMenu : Qt::CustomContextMenu);
    // L52：常驻提示随锁定态同步说明原因，不再一边禁用表内按钮一边承诺可双击加入。
    if (m_hintLabel != nullptr) {
        m_hintLabel->setText(active
            ? tr("抢票进行中，表格选择已锁定（双击/空格/表内预订按钮暂不可用）；停止抢票后可修改清单")
            : tr("双击行或按空格加入/取消抢票清单 · 单击仅高亮当前行 · 右键可批量选中"));
        m_hintLabel->setProperty("locked", active);
    }
}

bool TrainTableController::canAddNewTrain(const QString &trainTime) const
{
    if (m_config == nullptr || !m_config->grabSetting.acceptNewTrain) {
        return false;
    }
    // 只需要小时：split(':') 的第一段 toInt（失败为 0）。视图扫描零分配。
    const QStringView view(trainTime);
    const qsizetype sep = view.indexOf(QLatin1Char(':'));
    const int hour = (sep < 0 ? view : view.left(sep)).toInt();
    if (hour >= m_config->grabSetting.newTrainStartHour &&
        hour <= m_config->grabSetting.newTrainEndHour) {
        return true;
    }
    return false;
}

TrainTablePresentInfo TrainTableController::present(const core::TicketQueryResult &queryResult)
{
    TrainTablePresentInfo info;
    if (m_config == nullptr) {
        return info;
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

    // “可选车次”与表格同一批数据；抢票中不碰它，避免拖慢抢票，更不能在冻结
    // 快照之后重写 SelectionModel（N66：分析/下单用冻结快照，实时写模型会分叉）。
    // 只写选择模型，不再直接操作具体对话框的字段。
    if (m_selection != nullptr && !grabbing && !m_flowActive) {
        QList<core::TrainChoice> choices;
        for (const core::TrainRow &row : result.rows) {
            if (row.listable) {
                choices.append(row.choice());
            }
        }
        // L69：可选集合与本轮结果同源——先整体替换再收尾，旧的可选车次不会只增不删。
        m_selection->replaceKnownTrains(choices);
        m_selection->finishAddingTrains();
    }

    // P1-32：shown/total 与"本轮生效的筛选条件"同源取自本次 request，
    // 与 core::TrainRowBuilder::build 的三道过滤一一对应，避免提示与过滤漂移。
    info.shown = result.shownCount;
    info.total = result.totalCount;
    info.filtered = result.shownCount != result.totalCount;
    if (request.startHour != 0 || request.endHour != 24) {
        info.activeFilters.append(
            tr("出发时段 %1:00–%2:00")
                .arg(request.startHour, 2, 10, QLatin1Char('0'))
                .arg(request.endHour, 2, 10, QLatin1Char('0')));
    }
    if (!request.types.showsEverything()) {
        QStringList hiddenTypes;
        for (const QChar &type : request.types.hiddenTypes()) {
            hiddenTypes.append(QString(type));
        }
        std::sort(hiddenTypes.begin(), hiddenTypes.end());
        info.activeFilters.append(tr("隐藏车型 %1").arg(hiddenTypes.join(QStringLiteral("/"))));
    }
    if (request.filterSameCityStation && !request.fromStationName.isEmpty()
        && !request.toStationName.isEmpty()) {
        info.activeFilters.append(tr("过滤同城站"));
    }

    // M4：三态占位——无结果显示区间无车；服务端有车次但全被筛选隐藏时给出筛选原因
    // 与“调整筛选”入口；有展示行时隐藏空态覆盖层。（查询失败走 setQueryError 错误态。）
    if (!result.rows.empty() || !result.invalidRows.empty()) {
        setPlaceholder(QString());
    } else if (result.totalCount > 0 && result.shownCount == 0) {
        setFilteredEmptyPlaceholder(info.activeFilters);
    } else {
        setPlaceholder(tr("该区间暂无车次，试试相邻日期或车站"));
    }

    if (!request.wantExtras) {
        return info;
    }
    if (!info.filtered) {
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
    return info;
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
    // 显示模式由 writer 单一持有：主题切换重放数据时按最新模式重写，
    // 不会把刚切到的价格模式回退成余票。
    if (m_writer != nullptr) {
        m_writer->setShowPrice(showPrice);
    }
    const int rowCount = m_model->rowCount();
    // 与 TrainTableWidget 刷新路径共用同一票价色板（#B45309），避免两套 token。
    const QBrush orange = TrainTableWidget::priceBrush();
    const QBrush black = QBrush(QColor(0, 0, 0));
    // M41：价格/余票分别读专用备份角色 ESEATPRICEBACKUPROLE / ESEATAVAILBACKUPROLE，
    // 切换显示模式不需要重新查询，也不再借用 ToolTip/WhatsThis 存票价备份。
    const int role = showPrice ? ESEATPRICEBACKUPROLE : ESEATAVAILBACKUPROLE;

    // 逐格 setData 会给每个座位单元格 emit dataChanged；切换显示模式时把整段
    // 席别列的写入合并为一次重绘（与 refreshSelectedRows 同策略）。
    {
        QSignalBlocker blocker(m_model);
        m_view->setUpdatesEnabled(false);
        for (int i = 0; i < rowCount; i++) {
            // M41：运行图调整（暂停发售）无效行整行跳过——显示、弱化配色、提示与
            // kInvalidRowSortKey 沉底排序键都不随余票/票价切换被改写。
            if (m_model->data(m_model->index(i, ETRAINNOCOL), ETRAINTABLESORTROLE).toLongLong()
                == kInvalidRowSortKey) {
                continue;
            }
            for (int j = ESPECIALSEATCOL; j < EREMARKCOL; j++) {
                const QModelIndex index = m_model->index(i, j);
                if (j == ESEATSUMMARYCOL) {
                    // M17：摘要按独立角色取余票/票价摘要，ToolTip 同步成切换后的当前摘要，
                    // 配色也随状态变化（余票按有票/候补/无票着色，票价用价格色）。
                    // 运行图调整行 WhatsThis 为空，保持其 "--" 与弱化色不覆盖。
                    if (!index.data(Qt::WhatsThisRole).isValid()) {
                        continue;
                    }
                    const QString text = showPrice
                        ? index.data(ESEATSUMMARYPRICEROLE).toString()
                        : index.data(Qt::WhatsThisRole).toString();
                    const QBrush summaryColor = showPrice
                        ? TrainTableWidget::priceBrush()
                        : index.data(ESEATSUMMARYAVAILBRUSHROLE).value<QBrush>();
                    m_model->setData(index, text, Qt::DisplayRole);
                    m_model->setData(index, text, Qt::ToolTipRole);
                    m_model->setData(index, summaryColor, Qt::ForegroundRole);
                    const int keyRole = showPrice ? ESEATSUMMARYPRICESORTROLE
                                                  : ESEATSUMMARYAVAILSORTROLE;
                    const QVariant key = index.data(keyRole);
                    if (key.isValid()) {
                        m_model->setData(index, key, ETRAINTABLESORTROLE);
                    }
                    continue;
                }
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
        m_view->setUpdatesEnabled(true);
    }
    if (rowCount > 0) {
        emit m_model->dataChanged(m_model->index(0, ESPECIALSEATCOL),
                                  m_model->index(rowCount - 1, EREMARKCOL - 1));
        // H6：切换余票/票价后按当前表头箭头重排，避免箭头与行序背离。
        QHeaderView *header = m_view->horizontalHeader();
        const int sortColumn = header != nullptr ? header->sortIndicatorSection() : -1;
        if (header != nullptr && sortColumn >= 0 && sortColumn < ETRAINTABLECOLUMNENDTOTAL) {
            m_view->sortByColumn(sortColumn, header->sortIndicatorOrder());
        }
    }
}

void TrainTableController::setDetailMode(bool detail)
{
    const bool wasDetail = m_detailMode;
    m_detailMode = detail;
    // 切换模式前记下用户调过的列宽：只给新出现的列套默认值，
    // 两模式下都可见的列保持用户宽度，不再"一切换就全部重设"。
    QHeaderView *header = m_view->horizontalHeader();
    QVector<int> previousWidths(ETRAINTABLECOLUMNENDTOTAL, 0);
    if (header != nullptr) {
        for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
            previousWidths[column] = header->sectionSize(column);
        }
    }
    // 精简模式只留"其他"席别列；余票/票价都由摘要列承载。模型列序不变，
    // 因此 ButtonDelegate、价格档位和停靠站查询都不受影响。
    for (int column : compactHiddenColumns()) {
        m_view->setColumnHidden(column, !detail);
    }
    // 精简模式展示摘要列；完整模式已经有全部席别列，摘要反而重复。
    m_view->setColumnHidden(ESEATSUMMARYCOL, detail);
    // 拉伸列要用默认宽度：切换模式时既不能还回上一模式被拉伸后的宽度，
    // 也不能把当前模式的拉伸列当成用户调过的定宽恢复。
    const int previousStretchColumn = wasDetail ? EREMARKCOL : ESEATSUMMARYCOL;
    const int stretchColumn = detail ? EREMARKCOL : ESEATSUMMARYCOL;
    applyColumnWidths();
    if (header != nullptr) {
        for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
            if (m_view->isColumnHidden(column) || previousWidths[column] <= 0) {
                continue;
            }
            // 摘要列在两种模式下语义不同（完整模式宽度设为 0），单独处理。
            if (column == ESEATSUMMARYCOL || column == previousStretchColumn
                || column == stretchColumn) {
                continue;
            }
            header->resizeSection(column, previousWidths[column]);
        }
        applyStretchColumn();
    }
    reconcileSortColumn();
}

void TrainTableController::reconcileSortColumn()
{
    if (m_view == nullptr || m_view->horizontalHeader() == nullptr) {
        return;
    }
    QHeaderView *header = m_view->horizontalHeader();
    const int sortColumn = header->sortIndicatorSection();
    if (sortColumn < 0 || sortColumn >= ETRAINTABLECOLUMNENDTOTAL
        || !m_view->isColumnHidden(sortColumn)) {
        return;
    }
    // L54/M12：席别列在精简模式被收起时，不能把排序箭头悄悄换成摘要列（摘要文本排序
    // 与席别数值排序语义不同）；迁到恒可见的“出发时间”列并保持升降序。
    int target = ESTARTTIMECOL;
    if (m_view->isColumnHidden(target)) {
        target = -1;
        for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
            if (!m_view->isColumnHidden(column)) {
                target = column;
                break;
            }
        }
    }
    if (target >= 0) {
        m_view->sortByColumn(target, header->sortIndicatorOrder());
    }
}

QByteArray TrainTableController::saveHeaderState() const
{
    const QHeaderView *header = m_view->horizontalHeader();
    return header != nullptr ? header->saveState() : QByteArray();
}

void TrainTableController::restoreHeaderState(const QByteArray &state)
{
    QHeaderView *header = m_view->horizontalHeader();
    if (header == nullptr) {
        return;
    }
    if (state.isEmpty()) {
        // M12：无历史存档时同样落到出发时间，不回落第 0 列车次字典序。
        m_view->sortByColumn(ESTARTTIMECOL, Qt::AscendingOrder);
        return;
    }
    header->restoreState(state);
    // saveState 也保存了列的隐藏位；恢复后按当前显示模式重新对齐，
    // 避免历史状态把精简模式下应收起的席别列又显示出来。
    for (int column : compactHiddenColumns()) {
        m_view->setColumnHidden(column, !m_detailMode);
    }
    m_view->setColumnHidden(ESEATSUMMARYCOL, m_detailMode);
    applyStretchColumn();
    reconcileSortColumn();
    // 恢复的排序列若有效，马上重排一次，保证行序与箭头一致。
    const int sortColumn = header->sortIndicatorSection();
    if (sortColumn >= 0 && sortColumn < ETRAINTABLECOLUMNENDTOTAL
        && m_model->rowCount() > 0) {
        m_view->sortByColumn(sortColumn, header->sortIndicatorOrder());
    }
}

void TrainTableController::applyStretchColumn()
{
    QHeaderView *header = m_view->horizontalHeader();
    if (header == nullptr) {
        return;
    }
    // 先清掉历史残留的 Stretch：restoreState()/模式切换可能把上一模式的
    // 拉伸列带过来，不清会让摘要列和备注列同时参与分配，表现随平台字体
    // 度量与已保存的表头状态漂移。
    for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
        if (header->sectionResizeMode(column) == QHeaderView::Stretch) {
            header->setSectionResizeMode(column, QHeaderView::Interactive);
        }
    }

    // 精简模式拉伸摘要列：它承载常用席别概览，多出来的宽度应该给它读内容。
    // 完整模式下摘要列隐藏，才退回由备注列吸收剩余空间。
    const int stretchColumn = (!m_detailMode && !m_view->isColumnHidden(ESEATSUMMARYCOL))
                                  ? ESEATSUMMARYCOL : EREMARKCOL;
    if (!m_view->isColumnHidden(stretchColumn)) {
        header->setSectionResizeMode(stretchColumn, QHeaderView::Stretch);
    }
}

void TrainTableController::applyColumnWidths()
{
    QHeaderView *header = m_view->horizontalHeader();
    if (header == nullptr) {
        return;
    }
    // 关键列给固定、可预期的宽度；席别列紧凑且居中；剩余宽度由
    // applyStretchColumn() 按显示模式统一分配，不写死在某一列上。
    // 窗口窄于总宽时出现横向滚动，而不是把 18 列一起压扁。
    const int compactWidth = 72;
    const int seatWidth = 76;
    for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
        header->setSectionResizeMode(column, QHeaderView::Interactive);
    }
    header->resizeSection(ETRAINNOCOL, 78);
    header->resizeSection(EFROMSTATIONCOL, 96);
    header->resizeSection(ETOSTATIONCOL, 96);
    header->resizeSection(ESTARTTIMECOL, 72);
    header->resizeSection(EARRIVETIMECOL, 72);
    header->resizeSection(EUSEDTIMECOL, compactWidth);
    for (int column = ESPECIALSEATCOL; column < EREMARKCOL; ++column) {
        if (column != ESEATSUMMARYCOL) {
            header->resizeSection(column, seatWidth);
        }
    }
    // M17：摘要要装下“二等:有 一等:无 …”约 250–280px 内容；默认给到 280px，超出部分省略 + tooltip 全文。
    header->resizeSection(ESEATSUMMARYCOL, m_detailMode ? 0 : 280);
    header->resizeSection(EREMARKCOL, 96);
    applyStretchColumn();
}

void TrainTableController::setPlaceholder(const QString &text)
{
    m_placeholder = text;
    m_hasError = false;
    m_placeholderRich = false;
    updateEmptyState();
}

void TrainTableController::setFilteredEmptyPlaceholder(const QStringList &activeFilters)
{
    QString detail;
    if (!activeFilters.isEmpty()) {
        detail = tr("<br><span style=\"font-size:12px;\">生效筛选：%1</span>")
                     .arg(activeFilters.join(QStringLiteral(" · ")).toHtmlEscaped());
    }
    // M31：去掉写死链接色，随主题 QPalette::Link 自动适配。
    m_placeholder = tr("当前筛选条件下无车次%1<br><a href=\"adjustFilter\">调整筛选</a>")
                        .arg(detail);
    m_hasError = false;
    m_placeholderRich = true;
    updateEmptyState();
}

void TrainTableController::setQueryError(const QString &message)
{
    clearRows();
    m_placeholder = message.isEmpty() ? tr("查询失败，请稍后重试") : message;
    m_hasError = true;
    m_placeholderRich = false;
    updateEmptyState();
}

void TrainTableController::settleResultTableOnFailure(const QString &message)
{
    // 表非空（上一轮结果还在）时不动表，只在摘要/状态栏提示失败；
    // 表为空时把“正在查询…”占位切成错误态，避免永久停在“正在查询…”。
    const bool empty = m_model == nullptr || m_model->rowCount() == 0;
    if (empty) {
        setQueryError(message);
    }
}

void TrainTableController::setQueryPending()
{
    // #4：同条件刷新不再清空整张表。clearRows() 会删掉全部行、指纹和选中缓存，
    // 回包后重建造成闪烁、滚动条跳动与选中态丢失；超时路径本就要求"保留上一轮结果"。
    // 查询条件真正变化（换站/换日期）时，MainWindow 的 selectionChanged 已显式
    // 调用 clearRows()，这里无需重复清表。表非空时占位文字不显示（updateEmptyState
    // 仅在空表显示），查询进行中由状态栏与结果摘要提示，不会误盖旧数据。
    setPlaceholder(tr("正在查询…"));
}

void TrainTableController::updateEmptyState()
{
    if (m_emptyLabel == nullptr) {
        return;
    }
    const bool empty = m_model == nullptr || m_model->rowCount() == 0;
    m_emptyLabel->setTextFormat(m_placeholderRich ? Qt::RichText : Qt::PlainText);
    m_emptyLabel->setText(m_placeholder);
    // 只有带“调整筛选”链接时才接收鼠标与键盘焦点；普通占位仍鼠标透明不挡视图。
    m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents, !m_placeholderRich);
    m_emptyLabel->setTextInteractionFlags(
        m_placeholderRich ? (Qt::LinksAccessibleByKeyboard | Qt::LinksAccessibleByMouse)
                          : Qt::NoTextInteraction);
    m_emptyLabel->setFocusPolicy(m_placeholderRich ? Qt::TabFocus : Qt::NoFocus);
    if (m_placeholderRich) {
        m_emptyLabel->setAccessibleName(tr("当前筛选条件下无车次。按回车打开筛选设置"));
    }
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
    const bool isViewEvent = m_view != nullptr
        && (watched == m_view || watched == m_view->viewport());
    if (isViewEvent && event->type() == QEvent::Resize && m_emptyLabel != nullptr) {
        m_emptyLabel->setGeometry(m_view->viewport()->rect());
    }
    // 键盘可达：空格/回车切换当前行，Esc 清空选择，不只依赖鼠标双击与右键菜单。
    // 返回 true 消费事件，避免 Space 被默认行选择消费、避免同一按键被两层过滤器重复处理。
    if (isViewEvent && event->type() == QEvent::KeyPress && m_selection != nullptr) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Space || key == Qt::Key_Return || key == Qt::Key_Enter) {
            const QModelIndex index = m_view->currentIndex();
            if (index.isValid()) {
                toggleTrainAtRow(index.row());
                return true;
            }
        } else if (key == Qt::Key_Escape) {
            // M14：Esc 只清表格高亮，不再无提示清空整个抢票清单（含往轮保留）。
            if (m_flowActive) {
                return true;
            }
            m_view->clearSelection();
            m_view->setCurrentIndex(QModelIndex());
            showRowWarning(tr("已取消表格高亮；如需清空抢票清单请在右侧清单中操作"));
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

void TrainTableController::refreshSelectedRows()
{
    if (m_model == nullptr || m_selection == nullptr) {
        return;
    }
    const QSet<core::TrainIdentifyKey> &selected = m_selection->trainSet();

    // 采集当前表格的行身份序列。排序会改变行序，所以按模型当前行序记录；
    // 只有"选中集合 + 行身份序列"都与上次相同时，已有标记才仍然有效。
    QVector<core::TrainIdentifyKey> rowKeys;
    rowKeys.reserve(m_model->rowCount());
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QStandardItem *train = m_model->item(row, ETRAINNOCOL);
        const QStandardItem *from = m_model->item(row, EFROMSTATIONCOL);
        const QStandardItem *to = m_model->item(row, ETOSTATIONCOL);
        if (train == nullptr || from == nullptr || to == nullptr) {
            rowKeys.append(core::TrainIdentifyKey());
            continue;
        }
        rowKeys.append(core::trainLabel(train->text(), from->text(), to->text()));
    }

    if (m_hasAppliedSelection && selected == m_lastAppliedSelection
        && rowKeys == m_lastAppliedRowKeys) {
        return;
    }

    const QIcon checkIcon = QApplication::style()->standardIcon(QStyle::SP_DialogApplyButton);
    // H7：选中行高亮随主题切换，暗色下不再出现刺眼浅蓝亮条。
    const QBrush selectedBrush(app::theme::currentDark()
                                   ? QColor(QStringLiteral("#24384C"))
                                   : QColor(232, 242, 252));
    // 逐格 setData 会给每个单元格 emit dataChanged 并使布局失效；批量选择一次
    // 刷新可到 300 行 × 19 列。屏蔽模型信号、关视图重绘，写完后只发一次覆盖
    // 全表的 dataChanged，合并为一次重绘。
    const bool rowsEmpty = rowKeys.isEmpty();
    {
        QSignalBlocker blocker(m_model);
        m_view->setUpdatesEnabled(false);
        for (int row = 0; row < rowKeys.size(); ++row) {
            const bool isSelected = !rowKeys[row].isEmpty() && selected.contains(rowKeys[row]);
            const QVariant background = isSelected ? QVariant(selectedBrush) : QVariant();
            const QVariant decoration = isSelected ? QVariant(checkIcon) : QVariant();
            for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
                const QModelIndex index = m_model->index(row, column);
                if (m_model->data(index, Qt::BackgroundRole) != background) {
                    m_model->setData(index, background, Qt::BackgroundRole);
                }
            }
            const QModelIndex trainIndex = m_model->index(row, ETRAINNOCOL);
            if (m_model->data(trainIndex, Qt::DecorationRole) != decoration) {
                m_model->setData(trainIndex, decoration, Qt::DecorationRole);
            }
            // P1-31：备注列"预订"按钮与抢票清单共用同一状态；已加入显示"已选"，
            // 让"单击高亮"与"加入清单"这两套选中态在行内也能一眼区分。
            const QModelIndex remarkIndex = m_model->index(row, EREMARKCOL);
            const QVariant selectedRole = isSelected ? QVariant(true) : QVariant(false);
            if (m_model->data(remarkIndex, RemarkSelectedRole) != selectedRole) {
                m_model->setData(remarkIndex, selectedRole, RemarkSelectedRole);
            }
        }
        m_view->setUpdatesEnabled(true);
    }
    if (!rowsEmpty) {
        emit m_model->dataChanged(m_model->index(0, 0),
                                  m_model->index(rowKeys.size() - 1, ETRAINTABLECOLUMNENDTOTAL - 1));
    }
    m_lastAppliedSelection = selected;
    m_lastAppliedRowKeys = std::move(rowKeys);
    m_hasAppliedSelection = true;
}

void TrainTableController::showRowWarning(const QString &message)
{
    emit rowWarning(message);
}

void TrainTableController::toggleTrainAtRow(int row)
{
    if (row < 0) {
        return;
    }
    // M15：运行图调整行不可加入抢票清单（双击/空格/备注按钮统一拦截）。
    if (!isRowBookable(row)) {
        showRowWarning(tr("列车运行图调整，暂停发售，不能加入抢票清单"));
        return;
    }
    const core::TrainIdentifyKey key = rowKey(row);
    if (!key.isEmpty()) {
        toggleTrain(key);
    }
}

void TrainTableController::toggleTrain(const core::TrainIdentifyKey &key)
{
    // P1-3：抓票/排队期间冻结一切选择入口（双击、空格、备注按钮都汇入此处），
    // 否则分析用实时选择、下单用冻结快照会分叉：双击取消唯一车次导致空转，
    // 双击新增不在确认框中的车次则被分析选中并下单。
    if (m_flowActive || key.isEmpty() || m_selection == nullptr) {
        return;
    }
    if (!m_selection->trainSet().contains(key)) {
        for (int row = 0; row < m_model->rowCount(); ++row) {
            if (rowKey(row) == key && !isRowBookable(row)) {
                showRowWarning(tr("列车运行图调整，暂停发售，不能加入抢票清单"));
                return;
            }
        }
    }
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
    m_showStopStationAction = showStopStation;
    // L11 / UI-2：停靠站查询在途、或多选时禁用并给出明确原因文案；
    // 停靠站信息只作用于单行，多选时不再静默只查第一行。
    connect(m_rightMenu, &QMenu::aboutToShow, this, [this]() {
        const bool busy = m_stopStationBusyChecker && m_stopStationBusyChecker();
        const int selectedCount = m_view->selectionModel() != nullptr
            ? m_view->selectionModel()->selectedRows().size() : 0;
        if (m_showStopStationAction != nullptr) {
            const bool multi = selectedCount > 1;
            m_showStopStationAction->setEnabled(!busy && !multi);
            m_showStopStationAction->setText(
                busy ? tr("显示停靠站信息（查询中…）")
                     : multi ? tr("显示停靠站信息（请先只选中一行）")
                             : tr("显示停靠站信息"));
        }
    });
}

QStringList TrainTableController::selectedStopStationArgs() const
{
    const QItemSelectionModel *selection = m_view->selectionModel();
    const QModelIndexList indexes = selection != nullptr ? selection->selectedRows() : QModelIndexList();
    // 右键已将点击行设为当前行；多选时菜单已禁用，这里只取单行作为防御。
    QModelIndex target = m_view->currentIndex();
    if (!target.isValid() && !indexes.isEmpty()) {
        target = indexes[0];
    }
    if (!target.isValid() || indexes.size() > 1) {
        return {};
    }

    const auto *model = dynamic_cast<const QStandardItemModel *>(target.model());
    if (model == nullptr) {
        return {};
    }

    QStringList args;
    const QList<int> columns = {ETRAINNOCOL, EFROMSTATIONCOL, ETOSTATIONCOL};
    for (int column : columns) {
        const QStandardItem *item = model->item(target.row(), column);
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
    // 批量收集车次键后一次性提交：旧的逐行 selectTrain/unselectTrain 会让 N 行
    // 触发 N 次 trainsChanged → N 次表格全表重刷 + N 次对话框重绘。
    QList<core::TrainIdentifyKey> keys;
    keys.reserve(indexList.size());
    bool skippedInvalid = false;
    for (const QModelIndex &index : indexList) {
        // M15：右键批量选中同样拒绝运行图调整行。
        if (!isRowBookable(index.row())) {
            skippedInvalid = true;
            continue;
        }
        const core::TrainIdentifyKey key = rowKey(index.row());
        if (!key.isEmpty()) {
            keys.append(key);
        }
    }
    if (skippedInvalid && add) {
        showRowWarning(tr("已跳过运行图调整、暂停发售的车次"));
    }
    if (keys.isEmpty()) {
        return;
    }
    SelectionModel *model = m_selection->selection();
    if (model == nullptr) {
        return;
    }
    model->beginBatch();
    if (add) {
        model->selectTrains(keys);
    } else {
        model->unselectTrains(keys);
    }
    model->endBatch();
}

void TrainTableController::addTrainFromRemark(const QModelIndex &index)
{
    // P1-31：备注按钮与双击/空格同语义——已加入时点击即取消，未加入时点击加入。
    // P1-3：抓票期间冻结入口（delegate 已禁用按钮，此处双保险）。
    if (!index.isValid()) {
        return;
    }
    toggleTrain(core::trainLabel(index.data(RemarkTrainCodeRole).toString(),
                                 index.data(RemarkFromStationRole).toString(),
                                 index.data(RemarkToStationRole).toString()));
}

} // namespace app
