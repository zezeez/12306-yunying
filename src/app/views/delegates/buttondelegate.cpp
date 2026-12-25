#include "app/views/delegates/buttondelegate.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <QStyleOptionButton>

ButtonDelegate::ButtonDelegate(QAbstractItemView *view, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_view(view)
{
}

void ButtonDelegate::setButtonsEnabled(bool enabled)
{
    if (m_buttonsEnabled == enabled) {
        return;
    }
    m_buttonsEnabled = enabled;
    if (m_view) {
        m_view->viewport()->update();
    }
}

void ButtonDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                           const QModelIndex &index) const
{
    if (!index.data(RemarkShowButtonRole).toBool()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    // P1-31：按钮与抢票清单共用同一选中态。已加入时显示"已选"并用浅蓝底区分，
    // 点击后反向取消；未加入时仍是 12306 的"预订"文案。
    const bool selected = index.data(RemarkSelectedRole).toBool();
    QStyleOptionButton btn;
    btn.rect = option.rect.adjusted(1, 1, -1, -1);
    btn.text = QFontMetrics(option.font).elidedText(
        selected ? tr("已选") : index.data(Qt::DisplayRole).toString(),
        Qt::ElideRight, qMax(0, btn.rect.width() - 8));
    btn.state = QStyle::State_Raised;
    if (selected) {
        btn.state |= QStyle::State_On;
        btn.palette.setColor(QPalette::Button, QColor(232, 242, 252));
        btn.palette.setColor(QPalette::ButtonText, QColor(18, 59, 109));
    }
    if (m_buttonsEnabled && (index.flags() & Qt::ItemIsEnabled)) {
        btn.state |= QStyle::State_Enabled;
    }
    if (option.state & QStyle::State_MouseOver) {
        btn.state |= QStyle::State_MouseOver;
    }
    if (m_pressed.isValid() && m_pressed == index) {
        btn.state |= QStyle::State_Sunken;
    }

    QStyle *style = option.widget ? option.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_PushButton, &btn, painter, option.widget);
}

bool ButtonDelegate::editorEvent(QEvent *event, QAbstractItemModel *model,
                                 const QStyleOptionViewItem &option,
                                 const QModelIndex &index)
{
    if (!index.data(RemarkShowButtonRole).toBool() || !m_buttonsEnabled ||
        !(model->flags(index) & Qt::ItemIsEnabled)) {
        return false;
    }

    if (event->type() == QEvent::MouseButtonPress) {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            m_pressed = QPersistentModelIndex(index);
            repaintCell(option);
            return true;
        }
    } else if (event->type() == QEvent::MouseButtonRelease) {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const bool wasPressed = (m_pressed == index);
            m_pressed = QPersistentModelIndex();
            repaintCell(option);
            if (wasPressed && option.rect.contains(me->position().toPoint())) {
                emit clicked(index);
            }
            return true;
        }
    }

    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

void ButtonDelegate::repaintCell(const QStyleOptionViewItem &option)
{
    if (m_view) {
        m_view->viewport()->update(option.rect);
    }
}
