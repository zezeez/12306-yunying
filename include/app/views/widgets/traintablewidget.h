#ifndef APP_UI_WIDGET_TRAINTABLEWIDGET_H
#define APP_UI_WIDGET_TRAINTABLEWIDGET_H

#include <QObject>
#include <QVector>

#include "core/selection/train_row.h"

class QBrush;
class QModelIndex;
class QStandardItemModel;
class QTableView;

namespace app {

// 把 core::TrainRow 写进 QStandardItemModel。
//
// 视图（QTableView）的所有权暂时还在 MainWindow：它还要装代理、右键菜单、选择模型，
// 一次性搬走收益不大、风险不小（阶段 4b 再考虑换成 QAbstractTableModel）。
// 这个类只负责"行 → 单元格"的映射，包括：
//   * 什么时候写、什么时候跳过（值没变就不 setData，批量刷新靠这个扛住性能）
//   * 颜色、对齐、ToolTip/WhatsThis/UserRole 这些 Qt 角色的约定
// 角色约定（M17）：普通席别列 ToolTip 存票价、WhatsThis 存余票文本；
// 余票摘要列 WhatsThis 存余票摘要、ESEATSUMMARYPRICEROLE 存票价摘要，
// ToolTipRole 始终存当前显示的摘要全文供悬停读取，applyShowType() 切换时同步更新。
class TrainTableWidget : public QObject
{
    Q_OBJECT
public:
    explicit TrainTableWidget(QTableView *view, QObject *parent = nullptr);

    // 写入行数据，返回本轮是否真正改写了行（false = 整表未变，可跳过排序）。
    bool showRows(const core::TrainRowResult &result, bool showPrice = false);
    // 模型行被外部清空（查询条件变更/查询失败）时重置缓存，
    // 保证下一轮重建 item。
    void reset();

    // 余票文本 → 颜色。switchTableTicketShowType() 从"票价"切回"余票"时也要用它重刷颜色，
    // 所以暴露成静态函数。
    static void applySeatColor(const QString &remain, QStandardItemModel *model,
                               const QModelIndex &index, bool canCandidate);
    // 票价文字色：显示票价切换与刷新路径共用同一色板，避免两套 token 漂移。
    static QBrush priceBrush();
    // H7：切换明暗主题后重设色板并重刷已缓存行。
    void applyPalette(bool dark);
    // 价格/余票显示模式的唯一持有者：applyShowType 切换后同步到这里，
    // 主题切换重放数据时使用最新模式而不是旧值。
    void setShowPrice(bool showPrice) { m_lastShowPrice = showPrice; }
    bool showPrice() const { return m_lastShowPrice; }

private:
    void writeRow(int rowIndex, const core::TrainRow &row, bool showPrice);
    void writeInvalidRow(int rowIndex, const core::TrainRow &row);

    // 上一轮写入的行内容（隐式共享，拷贝廉价）。逐行结构化比较，完全相同的行
    // 跳过整行写入，让"值没变就不 setData"从单元格级提升到行级，减少高频轮询下
    // 的角色写入；同时替代旧的 QByteArray 指纹，省去每行的多次小堆分配。
    QVector<core::TrainRow> m_lastRows;
    core::TrainRowResult m_lastInput;
    bool m_lastShowPrice = false;
    // 上一轮写入的行数：只有在行数增长时才需要扫描并补建空 item。
    int m_lastRowCount = 0;

    QTableView *m_view = nullptr;
    QStandardItemModel *m_model = nullptr;
};

} // namespace app

#endif // APP_UI_WIDGET_TRAINTABLEWIDGET_H
