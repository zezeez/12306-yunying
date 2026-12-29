#include "app/views/delegates/buttondelegate.h"
#include "app/services/theme.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QStyle>
#include <QToolTip>

ButtonDelegate::ButtonDelegate(QAbstractItemView *view, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_view(view)
{
    m_dark = app::theme::currentDark();
    connect(&app::theme::Notifier::instance(), &app::theme::Notifier::darkChanged,
            this, &ButtonDelegate::setDark);
}

void ButtonDelegate::setDark(bool dark)
{
    if (m_dark == dark) {
        return;
    }
    m_dark = dark;
    if (m_view != nullptr) {
        m_view->viewport()->update();
    }
}

void ButtonDelegate::setButtonsEnabled(bool enabled)
{
    if (m_buttonsEnabled == enabled) {
        return;
    }
    m_buttonsEnabled = enabled;
    // 禁用时立即丢弃按下态，避免解锁后残留“按下中”或把旧释放当点击。
    m_pressed = QPersistentModelIndex();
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
    const bool enabled = m_buttonsEnabled && (index.flags() & Qt::ItemIsEnabled);
    const bool hovered = enabled && (option.state & QStyle::State_MouseOver);
    const bool pressed = enabled && m_pressed.isValid() && m_pressed == index;

    // L52：自绘背景/描边/文字，不再依赖平台 QStyle 对 palette/State_On 的处理
    // （部分原生样式忽略自定义 Button 色，导致悬停/按下/选中底色不生效）。
    // H7：暗色下使用同源深色色板，正文/边框对比度 ≥ 4.5:1。
    QColor background(m_dark ? QStringLiteral("#24384C") : QStringLiteral("#FFFFFF"));
    QColor border(m_dark ? QStringLiteral("#54718F") : QStringLiteral("#8BA3BE"));
    QColor textColor(m_dark ? QStringLiteral("#C9D6E4") : QStringLiteral("#16568C"));
    bool bold = false;

    if (!enabled) {
        background = QColor(m_dark ? QStringLiteral("#1A212B") : QStringLiteral("#EEF2F6"));
        border = QColor(m_dark ? QStringLiteral("#334152") : QStringLiteral("#CBD5E1"));
        textColor = QColor(m_dark ? QStringLiteral("#8A97A8") : QStringLiteral("#475569"));
    } else if (pressed) {
        background = QColor(m_dark ? QStringLiteral("#2E4F6B") : QStringLiteral("#B9D9F5"));
        border = QColor(m_dark ? QStringLiteral("#8FC1EE") : QStringLiteral("#16568C"));
        textColor = QColor(m_dark ? QStringLiteral("#FFFFFF") : QStringLiteral("#0D3E68"));
        bold = true;
    } else if (hovered && selected) {
        background = QColor(m_dark ? QStringLiteral("#2C4A64") : QStringLiteral("#C7E0FA"));
        border = QColor(m_dark ? QStringLiteral("#8FC1EE") : QStringLiteral("#1F6FB2"));
        textColor = QColor(m_dark ? QStringLiteral("#E6F0FA") : QStringLiteral("#123B6D"));
    } else if (selected) {
        background = QColor(m_dark ? QStringLiteral("#24384C") : QStringLiteral("#DCEBFC"));
        border = QColor(m_dark ? QStringLiteral("#8FC1EE") : QStringLiteral("#1F6FB2"));
        textColor = QColor(m_dark ? QStringLiteral("#8FC1EE") : QStringLiteral("#123B6D"));
    } else if (hovered) {
        background = QColor(m_dark ? QStringLiteral("#2C445C") : QStringLiteral("#EAF3FC"));
        border = QColor(m_dark ? QStringLiteral("#8FC1EE") : QStringLiteral("#1F6FB2"));
        textColor = QColor(m_dark ? QStringLiteral("#E6F0FA") : QStringLiteral("#123B6D"));
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRectF box = QRectF(option.rect).adjusted(2.0, 2.0, -2.0, -2.0);
    painter->setPen(QPen(border, 1.0));
    painter->setBrush(background);
    painter->drawRoundedRect(box, 4.0, 4.0);
    // M30：自绘按钮对键盘焦点给出 2px 高对比焦点环。
    if (option.state & QStyle::State_HasFocus) {
        QPen focusPen(QColor(m_dark ? QStringLiteral("#F5C15C") : QStringLiteral("#0D3E68")), 2.0);
        painter->setPen(focusPen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(box.adjusted(1.5, 1.5, -1.5, -1.5), 3.0, 3.0);
    }

    QFont font = option.font;
    if (bold || selected) {
        font.setBold(true);
    }
    painter->setFont(font);
    painter->setPen(textColor);
    const QString label = selected ? tr("已选") : index.data(Qt::DisplayRole).toString();
    const QString text = QFontMetrics(font).elidedText(label, Qt::ElideRight,
                                                      qMax(0, qRound(box.width()) - 8));
    painter->drawText(box, Qt::AlignCenter, text);
    painter->restore();
}

bool ButtonDelegate::editorEvent(QEvent *event, QAbstractItemModel *model,
                                 const QStyleOptionViewItem &option,
                                 const QModelIndex &index)
{
    if (event->type() == QEvent::Leave) {
        if (m_pressed.isValid()) {
            m_pressed = QPersistentModelIndex();
            if (m_view) {
                m_view->viewport()->update();
            }
        }
        return false;
    }

    // 释放事件即使落在非按钮格/已禁用格上，也必须清掉按下索引，防止残留。
    const bool leftRelease = event->type() == QEvent::MouseButtonRelease
                             && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton;

    if (!index.data(RemarkShowButtonRole).toBool() || !m_buttonsEnabled ||
        !(model->flags(index) & Qt::ItemIsEnabled)) {
        if (leftRelease && m_pressed.isValid()) {
            m_pressed = QPersistentModelIndex();
            repaintCell(option);
            return true;
        }
        return false;
    }

    if (event->type() == QEvent::MouseButtonPress) {
        QMouseEvent *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            m_pressed = QPersistentModelIndex(index);
            repaintCell(option);
            return true;
        }
    } else if (leftRelease) {
        const bool wasPressed = (m_pressed == index);
        m_pressed = QPersistentModelIndex();
        repaintCell(option);
        if (wasPressed && option.rect.contains(static_cast<QMouseEvent *>(event)->position().toPoint())) {
            emit clicked(index);
        }
        return true;
    }

    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

bool ButtonDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view,
                               const QStyleOptionViewItem &option,
                               const QModelIndex &index)
{
    if (event == nullptr || event->type() != QEvent::ToolTip
        || !index.data(RemarkShowButtonRole).toBool()) {
        return QStyledItemDelegate::helpEvent(event, view, option, index);
    }

    // L52：悬停提示按真实状态给出原因/动作，禁用不再无解释、文案不再自相矛盾。
    QString tip;
    if (!m_buttonsEnabled || !(index.flags() & Qt::ItemIsEnabled)) {
        tip = tr("抢票进行中已锁定，表内按钮暂不可点；请先停止抢票再修改清单");
    } else if (index.data(RemarkSelectedRole).toBool()) {
        tip = tr("已加入抢票清单；点击将此车次移出清单");
    } else {
        tip = tr("未加入清单；点击将该车次加入抢票清单");
    }
    if (view != nullptr) {
        QToolTip::showText(event->globalPos(), tip, view);
        event->accept();
    }
    return true;
}

void ButtonDelegate::repaintCell(const QStyleOptionViewItem &option)
{
    if (m_view) {
        m_view->viewport()->update(option.rect);
    }
}
