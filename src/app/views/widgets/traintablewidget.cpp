#include "app/views/widgets/traintablewidget.h"

#include "app/views/delegates/buttondelegate.h"
#include "app/views/traintablecolumn.h"
#include "core/domain/literals.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QMap>
#include <QStringList>
#include <QModelIndex>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QVariant>
#include <QTableView>

namespace app {

namespace {

// 只重写比较规则：显示文本仍是原字符串，数值键放在独立角色里。
class SortableTrainItem : public QStandardItem
{
public:
    bool operator<(const QStandardItem &other) const override
    {
        const QVariant left = data(ETRAINTABLESORTROLE);
        const QVariant right = other.data(ETRAINTABLESORTROLE);
        if (left.isValid() && right.isValid()) {
            return left.toLongLong() < right.toLongLong();
        }
        return QStandardItem::operator<(other);
    }
};

void setSortKey(QStandardItemModel *model, const QModelIndex &index, qint64 key)
{
    if (model != nullptr && index.isValid()) {
        model->setData(index, key, ETRAINTABLESORTROLE);
    }
}

const QColor kGreen(27, 127, 59);        // 有余票：深绿，白底对比度 ≥ 4.5:1
const QColor kGray(107, 114, 128);       // 无/不可候补
const QColor kOrange(180, 83, 9);        // 有数字余票：深橙
const QColor kPriceOrange(180, 83, 9);   // 票价
const QColor kBlack(0, 0, 0);
const QColor kTrainBlue(21, 101, 192);   // 车次/站名
const QColor kTimeVioletRed(162, 59, 94);
const QColor kDurationSlateGray(75, 85, 99);

QString shownText(const QModelIndex &index)
{
    return index.data(Qt::DisplayRole).toString();
}

// 一行渲染所需全部输入的指纹。字段拼进一个字节串后比较，任一字段变化都会
// 让指纹不同；抢票轮次里绝大多数车次的余票没变，整行可直接跳过。
// 用长度前缀分隔字段，避免 "1|23" 与 "12|3" 拼成同一个串。
QByteArray rowFingerprint(const core::TrainRow &row)
{
    QByteArray out;
    auto appendField = [&out](const QString &s) {
        const QByteArray bytes = s.toUtf8();
        out.append(QByteArray::number(bytes.size()));
        out.append(':');
        out.append(bytes);
        out.append('|');
    };
    appendField(row.trainCode);
    appendField(row.trainNo);
    appendField(row.fromStationName);
    appendField(row.toStationName);
    appendField(row.fromStationCode);
    appendField(row.toStationCode);
    appendField(row.startTime);
    appendField(row.arriveTime);
    appendField(row.duration);
    appendField(row.remark);
    out.append(QByteArray::number(row.spendDays));
    out.append('|');
    const auto flags = {row.fromIsStart, row.toIsEnd, row.invalid, row.fuxing,
                        row.zineng, row.donggan, row.remarkShowsButton};
    for (bool flag : flags) {
        out.append(flag ? '1' : '0');
    }
    out.append('|');
    for (const core::TrainSeatCell &cell : row.seats) {
        out.append(QByteArray::number(int(cell.bucket)));
        out.append(':');
        appendField(cell.text);
        out.append(QByteArray::number(cell.candidateAllowed ? 1 : 0));
        out.append(QByteArray::number(cell.hasText ? 1 : 0));
        out.append(QByteArray::number(cell.hasPrice ? 1 : 0));
        out.append(QByteArray::number(cell.showPrice ? 1 : 0));
        out.append(QByteArray::number(cell.price, 'f', 2));
        out.append(';');
    }
    return out;
}

// 余票摘要：把用户最常比较的席别压成一行，精简模式下不用横向滚动就能比价。
// 只列有数据的席别（文本为 "--" 的不列），按"二等 → 一等 → 商务 → 卧铺 → 座票"排序。
QString seatSummaryText(const core::TrainRow &row)
{
    static const QVector<core::PriceBucket> order = {
        core::PriceBucket::Second,          core::PriceBucket::First,
        core::PriceBucket::SpecialSeat,     core::PriceBucket::PremiumFirst,
        core::PriceBucket::SoftSleeper,     core::PriceBucket::HardSleeper,
        core::PriceBucket::DeluxeSoftSleeper, core::PriceBucket::SoftSeat,
        core::PriceBucket::HardSeat,        core::PriceBucket::NoSeat,
        core::PriceBucket::Other,
    };
    static const QMap<core::PriceBucket, QString> labels = {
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
    QMap<core::PriceBucket, QString> byBucket;
    for (const core::TrainSeatCell &cell : row.seats) {
        if (cell.hasText && !cell.text.isEmpty() && cell.text != _("--")) {
            byBucket.insert(cell.bucket, cell.text);
        }
    }
    QStringList parts;
    for (core::PriceBucket bucket : order) {
        const auto it = byBucket.constFind(bucket);
        if (it != byBucket.constEnd()) {
            parts.append(labels.value(bucket) + _(":") + it.value());
        }
    }
    return parts.isEmpty() ? _("--") : parts.join(_("  "));
}

} // namespace

} // namespace app

int trainClockSortKey(const QString &clock)
{
    const QStringList parts = clock.split(QLatin1Char(':'));
    if (parts.size() < 2) {
        return -1;
    }
    bool ok = false;
    const int hour = parts.at(0).toInt(&ok);
    if (!ok) {
        return -1;
    }
    const int minute = parts.at(1).toInt(&ok);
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
}

void TrainTableWidget::applySeatColor(const QString &remain, QStandardItemModel *model,
                                      const QModelIndex &index, bool canCandidate)
{
    if (model == nullptr || !index.isValid() || remain.isEmpty()) {
        return;
    }
    if (remain == _("有")) {
        model->setData(index, QBrush(kGreen), Qt::ForegroundRole);
    } else if (remain == _("无") || (remain == _("候补") && !canCandidate)) {
        // 有候补标记但这一席别不支持候补：与"无"同色，避免用户点了才发现点不了。
        model->setData(index, QBrush(kGray), Qt::ForegroundRole);
    } else if (remain == _("--")) {
        model->setData(index, QBrush(kBlack), Qt::ForegroundRole);
    } else {
        model->setData(index, QBrush(kOrange), Qt::ForegroundRole);
    }
}

void TrainTableWidget::showRows(const core::TrainRowResult &result)
{
    if (m_view == nullptr || m_model == nullptr) {
        return;
    }

    // 批量刷新：先插入行、再屏蔽信号，顺序不能颠倒。
    // QTableView 靠 rowsInserted 建立内部行缓存，必须在 blockSignals 之前让
    // setRowCount 发出该信号；之后 blockSignals 只挡逐格写数据的 dataChanged。
    // 若把屏蔽提到 setRowCount 之前，rowsInserted 被吞掉，视图行缓存永远为 0，
    // 模型里明明有 13 行、表格却一行不显示（实测 indexAt 落在无效区）。
    m_view->setUpdatesEnabled(false);

    const int rowCount = static_cast<int>(result.rows.size() + result.invalidRows.size());
    m_model->setRowCount(rowCount);
    m_model->blockSignals(true);

    // 先按新数据顺序算指纹：指纹没变、且该行 item 已存在时，整行写入可跳过。
    // 注意 setRowCount 扩容后新增行的 item 为空，必须补建 SortableTrainItem；
    // 这里不能只看指纹——行是复用的，扩容出来的空行没有 item。
    QVector<QByteArray> fingerprints;
    fingerprints.reserve(rowCount);
    for (const core::TrainRow &row : result.rows) {
        fingerprints.append(rowFingerprint(row));
    }
    for (const core::TrainRow &row : result.invalidRows) {
        fingerprints.append(rowFingerprint(row));
    }

    // 用可比较的子类填充空位：显示文本与排序键分离，时间/历时/余票按数值排序。
    // 已存在的 item 直接复用（含其 BackgroundRole/DecorationRole 等角色），
    // 不再每轮 new 一遍——否则 writeRow 里"值没变就不 setData"全部失效，
    // 高频抢票时每秒产生近万次对象分配与析构。
    bool hadMissingItem = false;
    for (int row = 0; row < rowCount; ++row) {
        for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
            if (m_model->item(row, column) == nullptr) {
                m_model->setItem(row, column, new SortableTrainItem);
                hadMissingItem = true;
            }
        }
    }

    // 整表跳过判定：指纹按行序逐个比较。controller 在写完行后会 sortByColumn
    // 重排模型行序，所以写入始终按 result 顺序覆盖 0..N，不能按行号局部跳过；
    // 只有"整个结果集（含顺序）逐行都没变"时才可整表复用上一轮的 item 内容。
    // 有空位被补建（首次渲染 / clearRows 后 / 扩容）时 item 是空的，必须写入。
    bool unchanged = !hadMissingItem && m_rowFingerprints.size() == fingerprints.size();
    if (unchanged) {
        for (int i = 0; i < fingerprints.size(); ++i) {
            if (m_rowFingerprints[i] != fingerprints[i]) {
                unchanged = false;
                break;
            }
        }
    }
    if (!unchanged) {
        int rowIndex = 0;
        for (const core::TrainRow &row : result.rows) {
            writeRow(rowIndex++, row);
        }
        for (const core::TrainRow &row : result.invalidRows) {
            writeInvalidRow(rowIndex++, row);
        }
    }
    m_rowFingerprints = std::move(fingerprints);

    m_model->blockSignals(false);
    m_view->setUpdatesEnabled(true);
}

void TrainTableWidget::writeRow(int rowIndex, const core::TrainRow &row)
{
    // 字体统一跟视图走，车次列只加粗，不再逐格写死“宋体 9pt”。
    QFont font = m_view != nullptr ? m_view->font() : QFont();
    font.setBold(true);

    // 车次
    QModelIndex index = m_model->index(rowIndex, ETRAINNOCOL);
    if (shownText(index) != row.trainCode) {
        m_model->setData(index, row.trainCode, Qt::DisplayRole);
        m_model->setData(index, row.trainCode, Qt::ToolTipRole);
        m_model->setData(index, QBrush(kTrainBlue), Qt::ForegroundRole);
        m_model->setData(index, font, Qt::FontRole);
        m_model->setData(index, row.trainNo, Qt::UserRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }

    // 出发站：装饰位是"是否始发站"，TextAlignmentRole 不写（保持默认左对齐）。
    index = m_model->index(rowIndex, EFROMSTATIONCOL);
    if (shownText(index) != row.fromStationName) {
        m_model->setData(index, row.fromStationName, Qt::DisplayRole);
        m_model->setData(index, row.fromStationName, Qt::ToolTipRole);
        m_model->setData(index, QBrush(kTrainBlue), Qt::ForegroundRole);
        m_model->setData(index, font, Qt::FontRole);
        m_model->setData(index, row.fromIsStart, Qt::DecorationRole);
        m_model->setData(index, row.fromStationCode, Qt::UserRole);
    }

    // 到达站：装饰位是"是否终点站"
    index = m_model->index(rowIndex, ETOSTATIONCOL);
    if (shownText(index) != row.toStationName) {
        m_model->setData(index, row.toStationName, Qt::DisplayRole);
        m_model->setData(index, row.toStationName, Qt::ToolTipRole);
        m_model->setData(index, QBrush(kTrainBlue), Qt::ForegroundRole);
        m_model->setData(index, font, Qt::FontRole);
        m_model->setData(index, row.toIsEnd, Qt::DecorationRole);
        m_model->setData(index, row.toStationCode, Qt::UserRole);
    }

    // 出发/到达时间
    index = m_model->index(rowIndex, ESTARTTIMECOL);
    if (shownText(index) != row.startTime) {
        m_model->setData(index, row.startTime, Qt::DisplayRole);
        m_model->setData(index, QBrush(kTimeVioletRed), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    setSortKey(m_model, index, trainClockSortKey(row.startTime));

    index = m_model->index(rowIndex, EARRIVETIMECOL);
    if (shownText(index) != row.arriveTime) {
        m_model->setData(index, row.arriveTime, Qt::DisplayRole);
        m_model->setData(index, QBrush(kTimeVioletRed), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    // 跨天天数写到达时间列的 UserRole；抢票中不算（保持旧值）。
    if (row.spendDays >= 0) {
        m_model->setData(index, row.spendDays, Qt::UserRole);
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
        m_model->setData(index, QBrush(kDurationSlateGray), Qt::ForegroundRole);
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
        m_model->setData(index, type, Qt::UserRole);

        if (cell.hasText && shownText(index) != cell.text) {
            m_model->setData(index, cell.text, Qt::DisplayRole);
            applySeatColor(cell.text, m_model, index, cell.candidateAllowed);
            m_model->setData(index, cell.text, Qt::WhatsThisRole);
            m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
        }

        if (cell.hasPrice) {
            m_model->setData(index, cell.price, Qt::ToolTipRole);
            if (cell.showPrice) {
                m_model->setData(index, cell.price, Qt::DisplayRole);
                m_model->setData(index, QBrush(kPriceOrange), Qt::ForegroundRole);
            }
        }
        setSortKey(m_model, index, trainSeatSortKey(shownText(index)));
    }

    // 余票摘要：精简模式下唯一的一行概览。完整模式下列会被隐藏，但数据仍照写，
    // 这样用户在"显示全部席别列/精简"之间来回切时不需要重查。
    index = m_model->index(rowIndex, ESEATSUMMARYCOL);
    if (shownText(index) != seatSummaryText(row)) {
        const QString summary = seatSummaryText(row);
        m_model->setData(index, summary, Qt::DisplayRole);
        m_model->setData(index, summary, Qt::ToolTipRole);
        m_model->setData(index, QBrush(kDurationSlateGray), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }

    // 备注列：只写数据和角色，按钮由 ButtonDelegate 画。
    index = m_model->index(rowIndex, EREMARKCOL);
    if (shownText(index) != row.remark) {
        m_model->setData(index, row.remark, Qt::DisplayRole);
    }
    m_model->setData(index, row.trainCode, RemarkTrainCodeRole);
    m_model->setData(index, row.fromStationName, RemarkFromStationRole);
    m_model->setData(index, row.toStationName, RemarkToStationRole);
    m_model->setData(index, row.remarkShowsButton, RemarkShowButtonRole);
    m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    m_model->setData(index, row.remark.length() > 4 ? QVariant(row.remark) : QVariant(),
                     Qt::ToolTipRole);
}

void TrainTableWidget::writeInvalidRow(int rowIndex, const core::TrainRow &row)
{
    QModelIndex index = m_model->index(rowIndex, ETRAINNOCOL);
    if (shownText(index) != row.trainCode) {
        m_model->setData(index, row.trainCode, Qt::DisplayRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
        m_model->setData(index, row.trainCode, Qt::ToolTipRole);
    }

    index = m_model->index(rowIndex, EFROMSTATIONCOL);
    if (shownText(index) != row.fromStationName) {
        m_model->setData(index, row.fromStationName, Qt::DisplayRole);
        m_model->setData(index, row.fromStationName, Qt::ToolTipRole);
    }

    index = m_model->index(rowIndex, ETOSTATIONCOL);
    if (shownText(index) != row.toStationName) {
        m_model->setData(index, row.toStationName, Qt::DisplayRole);
        m_model->setData(index, row.toStationName, Qt::ToolTipRole);
    }

    // 运行图调整：时间到备注前的所有列一律 "--"（含余票摘要）。
    for (int column = ESTARTTIMECOL; column < EREMARKCOL; ++column) {
        index = m_model->index(rowIndex, column);
        m_model->setData(index, _("--"), Qt::DisplayRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
        m_model->setData(index, QBrush(kBlack), Qt::ForegroundRole);
    }

    index = m_model->index(rowIndex, EREMARKCOL);
    m_model->setData(index, false, RemarkShowButtonRole);
    m_model->setData(index, row.remark, Qt::DisplayRole);
    m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    m_model->setData(index, row.remark, Qt::ToolTipRole);
}

} // namespace app
