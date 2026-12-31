#include "app/views/widgets/traintablewidget.h"

#include "app/views/delegates/buttondelegate.h"
#include "app/views/traintablecolumn.h"
#include "app/services/theme.h"
#include "core/domain/literals.h"

#include <QtGlobal>

#include <array>
#include <limits>

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QStringList>
#include <QStringView>
#include <QModelIndex>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QVariant>
#include <QTableView>

namespace app {

namespace {

// P1-33：运行图调整行的排序键哨兵 kInvalidRowSortKey 统一定义在 traintablecolumn.h，
// 与 applyShowType() 的无效行跳过判断共用同一常量。

// 只重写比较规则：显示文本仍是原字符串，数值键放在独立角色里。
class SortableTrainItem : public QStandardItem
{
public:
    bool operator<(const QStandardItem &other) const override
    {
        const QVariant left = data(ETRAINTABLESORTROLE);
        const QVariant right = other.data(ETRAINTABLESORTROLE);
        // 置底行优先于文本比较：车次/站名/备注列没有数值排序键，也必须能置底。
        const bool leftBottom = left.isValid() && left.toLongLong() == kInvalidRowSortKey;
        const bool rightBottom = right.isValid() && right.toLongLong() == kInvalidRowSortKey;
        if (leftBottom != rightBottom) {
            return rightBottom;
        }
        if (left.isValid() && right.isValid()) {
            return left.toLongLong() < right.toLongLong();
        }
        return QStandardItem::operator<(other);
    }
};

// 写前比较：QStandardItemModel::setData 即使写入相同值也会 emit dataChanged 并使
// 布局失效。高频轮询里绝大多数排序键/类型位没变，比较后再写可省掉大量无效信号。
void setDataIfChanged(QStandardItemModel *model, const QModelIndex &index,
                      const QVariant &value, int role)
{
    if (model != nullptr && index.isValid() && model->data(index, role) != value) {
        model->setData(index, value, role);
    }
}

void setSortKey(QStandardItemModel *model, const QModelIndex &index, qint64 key)
{
    setDataIfChanged(model, index, key, ETRAINTABLESORTROLE);
}

// M10/H7：浅底与暗底色板集中定义，按 app::theme::currentDark() 切换；
// 暗底 #1F2933/#1A212B 上正文与强调色对比度均 ≥ 4.5:1。
const QColor kGreen(23, 114, 53);        // 有余票：#177235，#E8F2FC 上 5.30:1
const QColor kGray(95, 107, 122);        // 无/不可候补：#5F6B7A，#E8F2FC 上 4.79:1
const QColor kOrange(161, 74, 8);        // 有数字余票：#A14A08，#E8F2FC 上 5.30:1
const QColor kPriceOrange(180, 83, 9);   // 票价
const QColor kBlack(0, 0, 0);
const QColor kTrainBlue(21, 101, 192);   // 车次/站名
const QColor kTimeVioletRed(162, 59, 94);
const QColor kDurationSlateGray(75, 85, 99);

QColor gGreen = kGreen;
QColor gGray = kGray;
QColor gOrange = kOrange;
QColor gPriceOrange = kPriceOrange;
QColor gBlack = kBlack;
QColor gTrainBlue = kTrainBlue;
QColor gTimeVioletRed = kTimeVioletRed;
QColor gDurationSlateGray = kDurationSlateGray;

void applyTablePalette(bool dark)
{
    if (dark) {
        gGreen = QColor(QStringLiteral("#5BD39B"));
        gGray = QColor(QStringLiteral("#8A97A8"));
        gOrange = QColor(QStringLiteral("#F5C15C"));
        gPriceOrange = QColor(QStringLiteral("#F5C15C"));
        gBlack = QColor(QStringLiteral("#C9D6E4"));
        gTrainBlue = QColor(QStringLiteral("#8FC1EE"));
        gTimeVioletRed = QColor(QStringLiteral("#F0A6C0"));
        gDurationSlateGray = QColor(QStringLiteral("#8A97A8"));
    } else {
        gGreen = QColor(23, 114, 53);
        gGray = QColor(95, 107, 122);
        gOrange = QColor(161, 74, 8);
        gPriceOrange = QColor(180, 83, 9);
        gBlack = QColor(0, 0, 0);
        gTrainBlue = QColor(21, 101, 192);
        gTimeVioletRed = QColor(162, 59, 94);
        gDurationSlateGray = QColor(75, 85, 99);
    }
}

QString shownText(const QModelIndex &index)
{
    return index.data(Qt::DisplayRole).toString();
}

// 一行渲染所需全部输入是否变化。早期实现把字段拼进一个 QByteArray 当指纹，
// 每行要做上百次 toUtf8()/QByteArray::number() 小分配（300 行约 3.7 万次）。
// 改为结构化逐字段比较：QString / QVector 都是隐式共享，缓存上一轮 TrainRow
// 只是递增引用计数，比较时相同对象直接短路，绝大多数车次的整行写入可跳过。
// 只比较 writeRow/writeInvalidRow 真正用到的字段；listable、seat.state 不写表格，
// 不参与比较（与旧指纹的字段集合保持一致）。
bool rowEquals(const core::TrainRow &a, const core::TrainRow &b)
{
    if (a.trainCode != b.trainCode || a.trainNo != b.trainNo
        || a.fromStationName != b.fromStationName || a.toStationName != b.toStationName
        || a.fromStationCode != b.fromStationCode || a.toStationCode != b.toStationCode
        || a.startTime != b.startTime || a.arriveTime != b.arriveTime
        || a.duration != b.duration || a.remark != b.remark
        || a.spendDays != b.spendDays
        || a.fromIsStart != b.fromIsStart || a.toIsEnd != b.toIsEnd
        || a.invalid != b.invalid || a.fuxing != b.fuxing
        || a.zineng != b.zineng || a.donggan != b.donggan
        || a.remarkShowsButton != b.remarkShowsButton) {
        return false;
    }
    if (a.seats.size() != b.seats.size()) {
        return false;
    }
    for (int i = 0; i < a.seats.size(); ++i) {
        const core::TrainSeatCell &x = a.seats[i];
        const core::TrainSeatCell &y = b.seats[i];
        // 旧指纹把 price 格式化到两位小数再比较，这里用同样的"分"精度判定。
        if (x.bucket != y.bucket || x.text != y.text
            || x.candidateAllowed != y.candidateAllowed
            || x.hasText != y.hasText || x.hasPrice != y.hasPrice
            || x.showPrice != y.showPrice
            || qAbs(x.price - y.price) >= 0.005) {
            return false;
        }
    }
    return true;
}

// 余票摘要：把用户最常比较的席别压成一行，精简模式下不用横向滚动就能比价。
// 只列有数据的席别（文本为 "--" 的不列），按"二等 → 一等 → 商务 → 卧铺 → 座票"排序。
// priceMode=true 时列价格而非余票数：精简模式隐藏席别列后，"显示票价"仍要能读到价。
QString seatSummaryText(const core::TrainRow &row, bool priceMode = false)
{
    // 固定顺序的档位→标签表，按 PriceBucket 整数值直接索引。
    // 旧实现每行构造一个 QMap<PriceBucket,QString>（红黑树节点堆分配）+ 两次
    // QMap 查找；改为栈上定长数组，抢票高频刷新下省掉这些小分配。
    struct BucketLabel {
        core::PriceBucket bucket;
        QString label;
    };
    static const BucketLabel kOrder[] = {
        {core::PriceBucket::Second, _("二等")},
        {core::PriceBucket::First, _("一等")},
        {core::PriceBucket::SpecialSeat, _("商务")},
        {core::PriceBucket::PremiumFirst, _("优一")},
        {core::PriceBucket::SoftSleeper, _("软卧")},
        {core::PriceBucket::HardSleeper, _("硬卧")},
        {core::PriceBucket::DeluxeSoftSleeper, _("高软")},
        {core::PriceBucket::SoftSeat, _("软座")},
        {core::PriceBucket::HardSeat, _("硬座")},
        {core::PriceBucket::NoSeat, _("无座")},
        {core::PriceBucket::Other, _("其他")},
    };
    constexpr int kBucketCount = int(core::PriceBucket::Other) + 1;
    std::array<QString, kBucketCount> byBucket;
    bool hasAvailableSeat = false;
    for (const core::TrainSeatCell &cell : row.seats) {
        const int bucket = int(cell.bucket);
        if (bucket < 0 || bucket >= kBucketCount) {
            continue;
        }
        if (cell.hasText && !cell.text.isEmpty() && cell.text != _("--")
            && cell.text != _("无") && cell.text != _("候补")) {
            hasAvailableSeat = true;
        }
        if (priceMode) {
            if (cell.hasPrice) {
                byBucket[bucket] = QString::number(cell.price, 'f', 1);
            }
        } else if (cell.hasText && !cell.text.isEmpty() && cell.text != _("--")) {
            byBucket[bucket] = cell.text;
        }
    }
    QStringList parts;
    for (const BucketLabel &entry : kOrder) {
        const QString &text = byBucket[int(entry.bucket)];
        if (!text.isEmpty()) {
            parts.append(entry.label + _(":") + text);
        }
    }
    if (parts.isEmpty()) {
        return _("--");
    }
    // H6：票价模式不能抹平余票状态，无票时显式带出"无票"提示。
    if (priceMode && !hasAvailableSeat) {
        parts.append(_("无票"));
    }
    return parts.join(_("  "));
}

// M17：摘要配色与席别单元格状态一致——有票绿、数字/可候补橙、全“无”或“--”灰。
QBrush summaryAvailBrush(const core::TrainRow &row)
{
    bool hasAvailable = false;
    bool hasNonEmpty = false;
    for (const core::TrainSeatCell &cell : row.seats) {
        if (!cell.hasText || cell.text.isEmpty() || cell.text == _("--")) {
            continue;
        }
        if (cell.text == _("无")) {
            continue;
        }
        hasNonEmpty = true;
        if (cell.text == _("有") || cell.text.toInt() > 0) {
            hasAvailable = true;
        }
    }
    if (hasAvailable) {
        return QBrush(gGreen);
    }
    if (hasNonEmpty) {
        return QBrush(gOrange);
    }
    return QBrush(gGray);
}

// 稳定行标识：模型按表头排序后行序与结果序不同，必须按身份匹配再写整行角色。
QString rowStableKey(const core::TrainRow &row)
{
    return row.trainCode + QLatin1Char('|') + row.fromStationName + QLatin1Char('|')
        + row.toStationName + QLatin1Char('|') + row.startTime + QLatin1Char('|')
        + row.trainNo;
}

QString modelRowStableKey(const QStandardItemModel *model, int row)
{
    const QStandardItem *train = model->item(row, ETRAINNOCOL);
    const QStandardItem *from = model->item(row, EFROMSTATIONCOL);
    const QStandardItem *to = model->item(row, ETOSTATIONCOL);
    const QStandardItem *start = model->item(row, ESTARTTIMECOL);
    if (train == nullptr || from == nullptr || to == nullptr || start == nullptr) {
        return QString();
    }
    return train->text() + QLatin1Char('|') + from->text() + QLatin1Char('|')
        + to->text() + QLatin1Char('|') + start->text() + QLatin1Char('|')
        + train->data(Qt::UserRole).toString();
}

// 摘要列数值排序键：余票模式汇总各席别余票权重，票价模式汇总价格总分。
qint64 summarySortKey(const core::TrainRow &row, bool priceMode)
{
    qint64 total = 0;
    for (const core::TrainSeatCell &cell : row.seats) {
        if (priceMode) {
            if (cell.hasPrice) {
                total += qRound64(cell.price * 10);
            }
        } else if (cell.hasText) {
            total += trainSeatSortKey(cell.text);
        }
    }
    return total;
}

} // namespace

} // namespace app

int trainClockSortKey(const QString &clock)
{
    // 与 clockMinutes 不同：这里只要求前两段可解析，多余的段（"12:30:45"）忽略。
    // 逐字扫描两个字段，保持 split + toInt(&ok) 的严格校验语义，零分配。
    const QStringView view(clock);
    const qsizetype sep = view.indexOf(QLatin1Char(':'));
    if (sep < 0) {
        return -1;
    }
    bool ok = false;
    const int hour = view.left(sep).toInt(&ok);
    if (!ok) {
        return -1;
    }
    const qsizetype tail = view.indexOf(QLatin1Char(':'), sep + 1);
    const QStringView minuteView =
        tail < 0 ? view.mid(sep + 1) : view.mid(sep + 1, tail - sep - 1);
    const int minute = minuteView.toInt(&ok);
    if (!ok) {
        return -1;
    }
    return hour * 60 + minute;
}

qint64 trainSeatSortKey(const QString &text)
{
    if (text == _("有")) {
        return 1000000;
    }
    if (text == _("候补")) {
        return 100000;
    }
    if (text == _("无")) {
        return 0;
    }
    if (text == _("--") || text.isEmpty()) {
        return -1;
    }
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (ok) {
        return static_cast<qint64>(value * 10);
    }
    return 1;
}

namespace app {

TrainTableWidget::TrainTableWidget(QTableView *view, QObject *parent)
    : QObject(parent)
    , m_view(view)
{
    m_model = qobject_cast<QStandardItemModel *>(view == nullptr ? nullptr : view->model());
    applyTablePalette(app::theme::currentDark());
}

void TrainTableWidget::applyPalette(bool dark)
{
    applyTablePalette(dark);
    if (m_lastInput.rows.isEmpty() && m_lastInput.invalidRows.isEmpty()) {
        return;
    }
    // 清掉行缓存后按当前色板重写所有单元格前景色。
    m_lastRows.clear();
    m_lastRowCount = 0;
    showRows(m_lastInput, m_lastShowPrice);
}

void TrainTableWidget::applySeatColor(const QString &remain, QStandardItemModel *model,
                                      const QModelIndex &index, bool canCandidate)
{
    if (model == nullptr || !index.isValid() || remain.isEmpty()) {
        return;
    }
    if (remain == _("有")) {
        model->setData(index, QBrush(gGreen), Qt::ForegroundRole);
    } else if (remain == _("无") || (remain == _("候补") && !canCandidate)) {
        // 有候补标记但这一席别不支持候补：与"无"同色，避免用户点了才发现点不了。
        model->setData(index, QBrush(gGray), Qt::ForegroundRole);
    } else if (remain == _("--")) {
        model->setData(index, QBrush(gBlack), Qt::ForegroundRole);
    } else {
        model->setData(index, QBrush(gOrange), Qt::ForegroundRole);
    }
}

QBrush TrainTableWidget::priceBrush()
{
    return QBrush(gPriceOrange);
}

void TrainTableWidget::reset()
{
    m_lastRows.clear();
    m_lastRowCount = 0;
}

bool TrainTableWidget::showRows(const core::TrainRowResult &result, bool showPrice)
{
    if (m_view == nullptr || m_model == nullptr) {
        return false;
    }

    // 批量刷新：先插入行、再屏蔽信号，顺序不能颠倒。
    // QTableView 靠 rowsInserted 建立内部行缓存，必须在 blockSignals 之前让
    // setRowCount 发出该信号；之后 blockSignals 只挡逐格写数据的 dataChanged。
    // 若把屏蔽提到 setRowCount 之前，rowsInserted 被吞掉，视图行缓存永远为 0，
    // 模型里明明有 13 行、表格却一行不显示（实测 indexAt 落在无效区）。
    // T12/#28：setUpdatesEnabled(false) 放在 unchanged 判定之后——整表未变时
    // 绝不触发 setUpdatesEnabled(true) 的整张可见表重绘。
    const int rowCount = static_cast<int>(result.rows.size() + result.invalidRows.size());
    m_model->setRowCount(rowCount);
    m_model->blockSignals(true);

    // 按新数据顺序缓存行（隐式共享，拷贝只递增引用计数）；上一轮相同行可跳过写入。
    // 注意 setRowCount 扩容后新增行的 item 为空，必须补建 SortableTrainItem；
    // 这里不能只看内容是否相同——行是复用的，扩容出来的空行没有 item。
    QVector<core::TrainRow> currentRows;
    currentRows.reserve(rowCount);
    currentRows.append(result.rows);
    currentRows.append(result.invalidRows);

    // 用可比较的子类填充空位：显示文本与排序键分离，时间/历时/余票按数值排序。
    // 已存在的 item 直接复用（含其 BackgroundRole/DecorationRole 等角色），
    // 不再每轮 new 一遍——否则 writeRow 里"值没变就不 setData"全部失效，
    // 高频抢票时每秒产生近万次对象分配与析构。
    // 只有行数增长时才新增了没有 item 的行；行数不变/减少时 0..rowCount-1 的
    // item 上一轮已建好，无需再全表扫描一遍（300 行 × 19 列 = 5700 次判空）。
    bool hadMissingItem = false;
    if (rowCount > m_lastRowCount) {
        for (int row = 0; row < rowCount; ++row) {
            for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
                if (m_model->item(row, column) == nullptr) {
                    m_model->setItem(row, column, new SortableTrainItem);
                    hadMissingItem = true;
                }
            }
        }
    }
    m_lastRowCount = rowCount;

    // 整表跳过判定：按行序逐行结构化比较，并记录逐行变化位图。
    // controller 在写完行后会 sortByColumn 重排模型行序，所以写入始终按 result
    // 顺序覆盖 0..N，不能按行号局部跳过；但只有发生变化的车次才需要 writeRow。
    // 有空位被补建（首次渲染 / 扩容）时 item 是空的，必须写入。
    bool unchanged = !hadMissingItem && m_lastRows.size() == currentRows.size();
    QVector<bool> rowChanged(currentRows.size(), true);
    if (unchanged) {
        for (int i = 0; i < currentRows.size(); ++i) {
            if (!rowEquals(m_lastRows[i], currentRows[i])) {
                rowChanged[i] = true;
                unchanged = false;
            } else {
                rowChanged[i] = false;
            }
        }
        if (unchanged) {
            m_lastRows = std::move(currentRows);
            m_model->blockSignals(false);
            return false;
        }
    }
    m_view->setUpdatesEnabled(false);
    {
        // H6/T12/#34：模型行序可能已被表头排序打乱，按稳定标识把新数据写回对应行，
        // 并只重写 rowChanged 命中的行，避免一行变动触发全表 11–12 席别逐格读写。
        QHash<QString, int> newIndexByKey;
        newIndexByKey.reserve(currentRows.size());
        for (int i = 0; i < currentRows.size(); ++i) {
            newIndexByKey.insert(rowStableKey(currentRows[i]), i);
        }
        QVector<bool> written(currentRows.size(), false);
        QVector<int> freeRows;
        auto writeByIndex = [this, &currentRows, &result, showPrice](int modelRow, int idx) {
            const core::TrainRow &row = currentRows.at(idx);
            if (idx < result.rows.size()) {
                writeRow(modelRow, row, showPrice);
            } else {
                writeInvalidRow(modelRow, row);
            }
        };
        for (int modelRow = 0; modelRow < rowCount; ++modelRow) {
            const QString key = modelRowStableKey(m_model, modelRow);
            auto it = newIndexByKey.constFind(key);
            if (it != newIndexByKey.constEnd() && !key.isEmpty() && !written[it.value()]) {
                const int idx = it.value();
                if (rowChanged[idx]) {
                    writeByIndex(modelRow, idx);
                }
                // 未变化的行原样保留；无论是否重写都标记为已占用，不得进入 freeRows
                // 被其他变化行覆盖（否则未变化车次会从表中消失）。
                written[idx] = true;
            } else {
                freeRows.append(modelRow);
            }
        }
        int freePos = 0;
        for (int idx = 0; idx < currentRows.size() && freePos < freeRows.size(); ++idx) {
            if (written[idx] || !rowChanged[idx]) {
                continue;
            }
            writeByIndex(freeRows.at(freePos++), idx);
        }
    }
    m_lastRows = std::move(currentRows);
    m_lastInput = result;
    m_lastShowPrice = showPrice;

    m_model->blockSignals(false);
    m_view->setUpdatesEnabled(true);
    return true;
}

void TrainTableWidget::writeRow(int rowIndex, const core::TrainRow &row, bool showPrice)
{
    // 字体统一跟视图走，车次列只加粗，不再逐格写死“宋体 9pt”。
    QFont font = m_view != nullptr ? m_view->font() : QFont();
    font.setBold(true);

    // 车次
    QModelIndex index = m_model->index(rowIndex, ETRAINNOCOL);
    if (shownText(index) != row.trainCode) {
        m_model->setData(index, row.trainCode, Qt::DisplayRole);
        m_model->setData(index, row.trainCode, Qt::ToolTipRole);
        m_model->setData(index, QBrush(gTrainBlue), Qt::ForegroundRole);
        m_model->setData(index, font, Qt::FontRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    // 元数据角色不随显示文本是否变化而跳过：trainNo 变了但车次文本没变时
    // UserRole 也必须同步，否则稳定键与后续查询会读到陈旧值。
    m_model->setData(index, row.trainNo, Qt::UserRole);

    // 出发站：装饰位是"是否始发站"，TextAlignmentRole 不写（保持默认左对齐）。
    index = m_model->index(rowIndex, EFROMSTATIONCOL);
    if (shownText(index) != row.fromStationName) {
        m_model->setData(index, row.fromStationName, Qt::DisplayRole);
        m_model->setData(index,
                         row.fromStationName + (row.fromIsStart ? _("（始发站）") : _("（过路站）")),
                         Qt::ToolTipRole);
        m_model->setData(index, QBrush(gTrainBlue), Qt::ForegroundRole);
        m_model->setData(index, font, Qt::FontRole);
    }
    // 元数据角色（始发标记/站码）与显示文本解耦，独立同步。
    m_model->setData(index, row.fromIsStart, Qt::DecorationRole);
    m_model->setData(index, row.fromStationCode, Qt::UserRole);

    // 到达站：装饰位是"是否终点站"
    index = m_model->index(rowIndex, ETOSTATIONCOL);
    if (shownText(index) != row.toStationName) {
        m_model->setData(index, row.toStationName, Qt::DisplayRole);
        m_model->setData(index,
                         row.toStationName + (row.toIsEnd ? _("（终到站）") : _("（过路站）")),
                         Qt::ToolTipRole);
        m_model->setData(index, QBrush(gTrainBlue), Qt::ForegroundRole);
        m_model->setData(index, font, Qt::FontRole);
    }
    // 终到标记/站码同样与显示文本解耦。
    m_model->setData(index, row.toIsEnd, Qt::DecorationRole);
    m_model->setData(index, row.toStationCode, Qt::UserRole);

    // 出发/到达时间
    index = m_model->index(rowIndex, ESTARTTIMECOL);
    if (shownText(index) != row.startTime) {
        m_model->setData(index, row.startTime, Qt::DisplayRole);
        m_model->setData(index, QBrush(gTimeVioletRed), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    setSortKey(m_model, index, trainClockSortKey(row.startTime));

    index = m_model->index(rowIndex, EARRIVETIMECOL);
    if (shownText(index) != row.arriveTime) {
        m_model->setData(index, row.arriveTime, Qt::DisplayRole);
        m_model->setData(index, QBrush(gTimeVioletRed), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    // 跨天天数写到达时间列的 UserRole；抢票中不算（保持旧值）。
    if (row.spendDays >= 0) {
        m_model->setData(index, row.spendDays, Qt::UserRole);
        // 保留 7pt“+N”这一 12306 惯例，但把完整语义补进 tooltip 与无障碍描述，
        // 色弱/读屏用户也能知道是次日到达。
        const QString arrivalTip = row.spendDays > 0
            ? _("%1 到达（+%2 天）· 历时 %3").arg(row.arriveTime)
                  .arg(row.spendDays).arg(row.duration)
            : _("当日 %1 到达 · 历时 %2").arg(row.arriveTime).arg(row.duration);
        m_model->setData(index, arrivalTip, Qt::ToolTipRole);
        m_model->setData(index, arrivalTip, Qt::AccessibleDescriptionRole);
    }
    {
        const int arriveMinutes = trainClockSortKey(row.arriveTime);
        if (arriveMinutes >= 0) {
            setSortKey(m_model, index,
                       arriveMinutes + qMax(0, row.spendDays) * 24 * 60);
        }
    }

    // 历时
    index = m_model->index(rowIndex, EUSEDTIMECOL);
    if (shownText(index) != row.duration) {
        m_model->setData(index, row.duration, Qt::DisplayRole);
        m_model->setData(index, QBrush(gDurationSlateGray), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    setSortKey(m_model, index, trainClockSortKey(row.duration));

    // 席别
    for (const core::TrainSeatCell &cell : row.seats) {
        index = m_model->index(rowIndex, columnOfPriceBucket(cell.bucket));

        // 车次类型位是独立于文本的元数据（决定"其他"列画哪几个图标）。
        // 表格行是 setRowCount 复用的：即使文本和上次相同（"其他"列多数是 "--"），
        // 车次类型也可能已经变了。类型位必须无条件重写，
        // 否则 delegate 会按上一次的位继续画图标，形成残留。
        int type = 0;
        SETCANCANDIDATE(type, cell.candidateAllowed);
        if (cell.bucket == core::PriceBucket::Other) {
            SETFUXING(type, row.fuxing);
            SETZINENG(type, row.zineng);
            SETDONGGAN(type, row.donggan);
        }
        // 值变了才写：类型位仍在每次 writeRow 中计算，角色残留防护不变。
        const int previousType = m_model->data(index, Qt::UserRole).toInt();
        setDataIfChanged(m_model, index, type, Qt::UserRole);

        if (cell.hasText) {
            if (shownText(index) != cell.text) {
                m_model->setData(index, cell.text, Qt::DisplayRole);
                applySeatColor(cell.text, m_model, index, cell.candidateAllowed);
                m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
            } else if (CANCANDIDATE(previousType) != cell.candidateAllowed
                       && !(cell.showPrice && cell.hasPrice)) {
                // L79：文本仍是“候补”但可候补位翻转时重刷前景色（灰 <-> 橙），
                // 除非当前正在显示票价（票价前景色由下方 hasPrice 分支统一写）。
                applySeatColor(cell.text, m_model, index, cell.candidateAllowed);
            }
            setDataIfChanged(m_model, index, cell.text, Qt::WhatsThisRole);
            setDataIfChanged(m_model, index, cell.text, ESEATAVAILBACKUPROLE);
        } else {
            // P1-33：只有票价、没有余票文本的席别不能残留上一轮的余票备份。
            setDataIfChanged(m_model, index, QVariant(), Qt::WhatsThisRole);
            setDataIfChanged(m_model, index, QVariant(), ESEATAVAILBACKUPROLE);
        }

        if (cell.hasPrice) {
            setDataIfChanged(m_model, index, cell.price, Qt::ToolTipRole);
            setDataIfChanged(m_model, index, cell.price, ESEATPRICEBACKUPROLE);
            if (cell.showPrice) {
                m_model->setData(index, cell.price, Qt::DisplayRole);
                m_model->setData(index, priceBrush(), Qt::ForegroundRole);
            }
        } else {
            // P1-33：缺价席别必须清掉复用 item 上上一轮残留的价格 tooltip 与票价备份。
            setDataIfChanged(m_model, index, QVariant(), Qt::ToolTipRole);
            setDataIfChanged(m_model, index, QVariant(), ESEATPRICEBACKUPROLE);
        }
        setSortKey(m_model, index, trainSeatSortKey(shownText(index)));
    }

    // M17：角色写入必须移出“文本是否变化”守卫——余票文本不变但票价变了时，
    // 旧写法不更新摘要角色，导致 ToolTip/模式切换仍是旧票价。这里用 setDataIfChanged
    // 做幂等比较写入，值没变时本身也不会多发 dataChanged。
    // 角色约定：WhatsThis = 余票摘要，ESEATSUMMARYPRICEROLE = 票价摘要，
    // ToolTip = 当前显示的摘要（完整文本，供窄列悬停读全），Display = 当前模式摘要。
    index = m_model->index(rowIndex, ESEATSUMMARYCOL);
    const QString summary = seatSummaryText(row);
    const QString priceSummary = seatSummaryText(row, true);
    const QString currentSummary = showPrice ? priceSummary : summary;
    const QBrush availBrush = summaryAvailBrush(row);
    setDataIfChanged(m_model, index, currentSummary, Qt::DisplayRole);
    setDataIfChanged(m_model, index, currentSummary, Qt::ToolTipRole);
    setDataIfChanged(m_model, index, summary, Qt::WhatsThisRole);
    setDataIfChanged(m_model, index, priceSummary, ESEATSUMMARYPRICEROLE);
    setDataIfChanged(m_model, index, availBrush, ESEATSUMMARYAVAILBRUSHROLE);
    setDataIfChanged(m_model, index, showPrice ? priceBrush() : availBrush, Qt::ForegroundRole);
    setDataIfChanged(m_model, index, Qt::AlignCenter, Qt::TextAlignmentRole);
    // 摘要列数值排序键：余票/票价各自独立保存，applyShowType 切换时按模式切换并重排。
    setDataIfChanged(m_model, index, summarySortKey(row, false), ESEATSUMMARYAVAILSORTROLE);
    setDataIfChanged(m_model, index, summarySortKey(row, true), ESEATSUMMARYPRICESORTROLE);
    setDataIfChanged(m_model, index,
                     showPrice ? summarySortKey(row, true) : summarySortKey(row, false),
                     ETRAINTABLESORTROLE);

    // 备注列：只写数据和角色，按钮由 ButtonDelegate 画。
    index = m_model->index(rowIndex, EREMARKCOL);
    if (shownText(index) != row.remark) {
        m_model->setData(index, row.remark, Qt::DisplayRole);
    }
    setDataIfChanged(m_model, index, row.trainCode, RemarkTrainCodeRole);
    setDataIfChanged(m_model, index, row.fromStationName, RemarkFromStationRole);
    setDataIfChanged(m_model, index, row.toStationName, RemarkToStationRole);
    setDataIfChanged(m_model, index, row.remarkShowsButton, RemarkShowButtonRole);
    setDataIfChanged(m_model, index, Qt::AlignCenter, Qt::TextAlignmentRole);
    setDataIfChanged(m_model, index,
                     row.remark.length() > 4 ? QVariant(row.remark) : QVariant(),
                     Qt::ToolTipRole);
}

void TrainTableWidget::writeInvalidRow(int rowIndex, const core::TrainRow &row)
{
    // P1-33：表格行 item 在 setRowCount 后复用。运行图调整行必须把每一列的所有
    // 角色清干净，否则上一轮有效车次画的车型徽标(UserRole)、起终点图标
    // (DecorationRole)、选中勾/BackgroundRole、加粗字体、价格 tooltip 与排序键
    // 都会残留到暂停发售的行上。
    const QString tip = _("列车运行图调整，暂停发售");
    const QFont neutralFont = m_view != nullptr ? m_view->font() : QFont();
    const QBrush muted(gGray);
    for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
        const QModelIndex index = m_model->index(rowIndex, column);
        QString display = _("--");
        if (column == ETRAINNOCOL) {
            display = row.trainCode;
        } else if (column == EFROMSTATIONCOL) {
            display = row.fromStationName;
        } else if (column == ETOSTATIONCOL) {
            display = row.toStationName;
        } else if (column == EREMARKCOL) {
            display = row.remark;
        }

        setDataIfChanged(m_model, index, display, Qt::DisplayRole);
        setDataIfChanged(m_model, index, Qt::AlignCenter, Qt::TextAlignmentRole);
        setDataIfChanged(m_model, index, muted, Qt::ForegroundRole);
        setDataIfChanged(m_model, index, neutralFont, Qt::FontRole);
        setDataIfChanged(m_model, index, tip, Qt::ToolTipRole);
        setDataIfChanged(m_model, index, QVariant(), Qt::WhatsThisRole);
        setDataIfChanged(m_model, index, QVariant(), ESEATPRICEBACKUPROLE);
        setDataIfChanged(m_model, index, QVariant(), ESEATAVAILBACKUPROLE);
        setDataIfChanged(m_model, index, QVariant(), Qt::AccessibleDescriptionRole);
        // IconDelegate：起/终点列 DecorationRole=false 画中性过站图标；
        // 其他列清空，避免残留"已选"对勾；EOTHERCOL 清掉 UserRole 车型位。
        setDataIfChanged(m_model, index,
                         (column == EFROMSTATIONCOL || column == ETOSTATIONCOL)
                             ? QVariant(false) : QVariant(),
                         Qt::DecorationRole);
        setDataIfChanged(m_model, index, 0, Qt::UserRole);
        setSortKey(m_model, index, kInvalidRowSortKey);
        setDataIfChanged(m_model, index, QVariant(), Qt::BackgroundRole);
    }

    const QModelIndex remark = m_model->index(rowIndex, EREMARKCOL);
    setDataIfChanged(m_model, remark, false, RemarkShowButtonRole);
    setDataIfChanged(m_model, remark, false, RemarkSelectedRole);
    setDataIfChanged(m_model, remark, QVariant(), RemarkTrainCodeRole);
    setDataIfChanged(m_model, remark, QVariant(), RemarkFromStationRole);
    setDataIfChanged(m_model, remark, QVariant(), RemarkToStationRole);
}

} // namespace app
