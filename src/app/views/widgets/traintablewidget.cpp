#include "app/views/widgets/traintablewidget.h"

#include "app/views/delegates/buttondelegate.h"
#include "app/views/traintablecolumn.h"
#include "core/domain/literals.h"

#include <QBrush>
#include <QColor>
#include <QModelIndex>
#include <QStandardItemModel>
#include <QVariant>
#include <QTableView>

namespace app {

namespace {

const QColor kGreen(144, 238, 144);
const QColor kGray(190, 190, 190);
const QColor kOrange(238, 154, 73);
const QColor kPriceOrange(238, 118, 33);
const QColor kBlack(0, 0, 0);
const QColor kTrainBlue(99, 184, 255);
const QColor kTimeVioletRed(205, 104, 137);
const QColor kDurationSlateGray(122, 139, 139);

QString shownText(const QModelIndex &index)
{
    return index.data(Qt::DisplayRole).toString();
}

} // namespace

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
    } else if (remain == _("无")) {
        model->setData(index, QBrush(kGray), Qt::ForegroundRole);
    } else if (remain == _("--")) {
        model->setData(index, QBrush(kBlack), Qt::ForegroundRole);
    } else if (remain == _("候补") && !canCandidate) {
        // 有候补标记但这一席别不支持候补：灰色，避免用户点了才发现点不了。
        model->setData(index, QBrush(kGray), Qt::ForegroundRole);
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

    const int rowCount = result.rows.size() + result.invalidRows.size();
    m_model->setRowCount(rowCount);
    m_model->blockSignals(true);

    int rowIndex = 0;
    for (const core::TrainRow &row : result.rows) {
        writeRow(rowIndex++, row);
    }
    for (const core::TrainRow &row : result.invalidRows) {
        writeInvalidRow(rowIndex++, row);
    }

    m_model->blockSignals(false);
    m_view->setUpdatesEnabled(true);
}

void TrainTableWidget::writeRow(int rowIndex, const core::TrainRow &row)
{
    QFont font(_("宋体"));
    font.setBold(true);
    font.setPointSize(9);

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

    // 历时
    index = m_model->index(rowIndex, EUSEDTIMECOL);
    if (shownText(index) != row.duration) {
        m_model->setData(index, row.duration, Qt::DisplayRole);
        m_model->setData(index, QBrush(kDurationSlateGray), Qt::ForegroundRole);
        m_model->setData(index, Qt::AlignCenter, Qt::TextAlignmentRole);
    }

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

    // 运行图调整：时间到备注前的所有列一律 "--"。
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
