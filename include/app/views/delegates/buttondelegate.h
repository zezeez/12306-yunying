#ifndef BUTTONDELEGATE_H
#define BUTTONDELEGATE_H

#include <QPersistentModelIndex>
#include <QStyledItemDelegate>

// 备注/预订列用到的数据角色。统一放在这里，模型侧（TrainTableController::showRows）
// 和代理侧都用同一份定义，避免各处手写 Qt::UserRole + N。
enum RemarkCellRole {
    RemarkTrainCodeRole = Qt::UserRole + 100,
    RemarkFromStationRole,
    RemarkToStationRole,
    RemarkShowButtonRole,     // 该单元格是否按按钮绘制（无效车次为 false，退回普通文字）
    RemarkSelectedRole        // P1-31：该行是否已加入抢票清单，按钮显示"已选"并支持反向取消
};

class QAbstractItemView;

// 用 QStyle::CE_PushButton 把单元格画成按钮，不创建任何 QWidget。
// 这样每行不再有一个真实的 QPushButton：排序/模型重置不会错位，进出抢票模式
// 也只需要切换一次 enabled 标志而不是遍历所有行。
class ButtonDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit ButtonDelegate(QAbstractItemView *view, QObject *parent = nullptr);

    // 抢票模式下整列禁用（按钮变灰，点击被忽略）。
    void setButtonsEnabled(bool enabled);
    bool buttonsEnabled() const { return m_buttonsEnabled; }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option,
                     const QModelIndex &index) override;

    bool helpEvent(QHelpEvent *event, QAbstractItemView *view,
                   const QStyleOptionViewItem &option,
                   const QModelIndex &index) override;

signals:
    void clicked(const QModelIndex &index);

private slots:
    // H7/M30：主题切换时同步自绘按钮配色与焦点环。
    void setDark(bool dark);

private:
    void repaintCell(const QStyleOptionViewItem &option);

    QAbstractItemView *m_view = nullptr;
    QPersistentModelIndex m_pressed;
    bool m_buttonsEnabled = true;
    bool m_dark = false;
};

#endif // BUTTONDELEGATE_H
