#include "app/views/delegates/icondelegate.h"
#include "app/views/traintablecolumn.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"

#include <QApplication>
#include <QFontMetrics>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QStyle>

namespace {

// 自绘列只画图标和文字，背景必须显式交给 style 画，否则选中/交替行/hover
// 这三列与走 QStyledItemDelegate::paint 的列对不上（选中时尤其明显：白字白底）。
// 必须传 initStyleOption 之后的 option：它带着 index 的 Qt::BackgroundRole，
// "选中车次"行由 refreshSelectedRows() 写入浅蓝底，用原始 option 会丢掉这个
// brush，导致自绘列背景与默认列不一致。清空 text/icon 让 style 只绘制背景。
void paintItemBackground(QPainter *painter, const QStyleOptionViewItem &option)
{
    QStyleOptionViewItem bg = option;
    bg.text.clear();
    bg.icon = QIcon();
    bg.features &= ~QStyleOptionViewItem::HasDecoration;
    bg.features &= ~QStyleOptionViewItem::HasDisplay;
    QStyle *style = bg.widget ? bg.widget->style() : QApplication::style();
    painter->save();
    style->drawControl(QStyle::CE_ItemViewItem, &bg, painter, bg.widget);
    painter->restore();
}

} // namespace

IconDelegate::IconDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
    fu.load(_(":/icon/images/fu.ico"));
    zi.load(_(":/icon/images/zi.ico"));
    dong.load(_(":/icon/images/dong.ico"));
    start.load(_(":/icon/images/start.ico"));
    start.scaled(16, 16);
    pass.load(_(":/icon/images/pass.ico"));
    pass.scaled(16, 16);
    end.load(_(":/icon/images/end.ico"));
    end.scaled(16, 16);
}

void IconDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);

    bool isFu = false;
    bool isZi = false;
    bool isDong = false;
    bool isStart = false, isEnd = false;
    bool handled = false;
    int type = 0;
    int width;
    int spendDays;
    QString text;
    QString elided;
    QColor textColor;
    QRect rect;
    QPen pen(QColor(Qt::black), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

    /*if (option.state & QStyle::State_Selected) {
        pen.setColor(Qt::white);
    }*/

    switch (index.column()) {
    case EFROMSTATIONCOL:
        paintItemBackground(painter, opt);
        isStart = index.data(Qt::DecorationRole).toBool();
        text = index.data(Qt::DisplayRole).toString();
        rect = option.rect;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);  //抗锯齿
        painter->setRenderHints(QPainter::SmoothPixmapTransform);  //平滑像素图变换
        rect.setWidth(16);
        rect.setHeight(16);
        if (isStart) {
            painter->drawPixmap(rect, start);
        } else {
            painter->drawPixmap(rect, pass);
        }
        textColor = index.data(Qt::ForegroundRole).value<QBrush>().color();
        if (option.state & QStyle::State_Selected) {
            textColor = option.palette.color(QPalette::HighlightedText);
        }
        pen.setColor(textColor);
        painter->setPen(pen);
        painter->setFont(index.data(Qt::FontRole).value<QFont>());
        width = option.rect.width() - 18;
        elided = QFontMetrics(painter->font())
                                   .elidedText(text, Qt::ElideRight, qMax(0, width));
        rect = QRect(option.rect.x() + 18, option.rect.y(),
                     qMax(0, width), option.rect.height());
        painter->drawText(rect, Qt::AlignCenter, elided);
        painter->restore();
        break;
    case ETOSTATIONCOL:
        paintItemBackground(painter, opt);
        isEnd = index.data(Qt::DecorationRole).toBool();
        text = index.data(Qt::DisplayRole).toString();
        rect = option.rect;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);  //抗锯齿
        painter->setRenderHints(QPainter::SmoothPixmapTransform);  //平滑像素图变换
        rect.setWidth(16);
        rect.setHeight(16);
        if (isEnd) {
            painter->drawPixmap(rect, end);
        } else {
            painter->drawPixmap(rect, pass);
        }
        textColor = index.data(Qt::ForegroundRole).value<QBrush>().color();
        if (option.state & QStyle::State_Selected) {
            textColor = option.palette.color(QPalette::HighlightedText);
        }
        pen.setColor(textColor);
        painter->setPen(pen);
        painter->setFont(index.data(Qt::FontRole).value<QFont>());
        width = option.rect.width() - 18;
        elided = QFontMetrics(painter->font())
                                   .elidedText(text, Qt::ElideRight, qMax(0, width));
        rect = QRect(option.rect.x() + 18, option.rect.y(),
                     qMax(0, width), option.rect.height());
        painter->drawText(rect, Qt::AlignCenter, elided);
        painter->restore();
        break;
    case EARRIVETIMECOL:
        paintItemBackground(painter, opt);
        text = index.data(Qt::DisplayRole).toString();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHints(QPainter::SmoothPixmapTransform);
        pen.setColor(index.data(Qt::ForegroundRole).value<QBrush>().color());
        if (option.state & QStyle::State_Selected) {
            pen.setColor(option.palette.color(QPalette::HighlightedText));
        }
        painter->setPen(pen);
        painter->setFont(index.data(Qt::FontRole).value<QFont>());
        rect = painter->boundingRect(option.rect.x(), option.rect.y(),
                                     option.rect.width(),
                                     option.rect.height(), Qt::AlignCenter, text);
        painter->drawText(rect, text);

        spendDays = index.data(Qt::UserRole).toInt();
        if (spendDays > 0) {
            QFont font;
            font.setPointSize(7);
            painter->setFont(font);
            text = _("+%1").arg(spendDays);
            rect = painter->boundingRect(option.rect.x() + option.rect.width() - 18,
                                         option.rect.y() - 5,
                                         20,
                                         20,
                                         Qt::AlignCenter,
                                         text);
            painter->drawText(rect, text);
        }
        painter->restore();
        break;
    case EOTHERCOL:
        type = index.data(Qt::UserRole).toInt();
        isFu = ISFUXING(type);
        isZi = ISZINENG(type);
        isDong = ISDONGGAN(type);
        // 有图标时走自绘分支，补背景；无图标时下面的 !handled 走基类绘制，
        // 背景已由 QStyledItemDelegate::paint 负责，不要重复画。
        if (isFu || isZi || isDong) {
            paintItemBackground(painter, opt);
        }
        if (isFu) {
            painter->save();
            rect = option.rect;
            rect.setLeft(rect.left());
            rect.setTopLeft(QPoint(rect.x(), rect.y() + 2));
            rect.setWidth(16);
            rect.setHeight(option.rect.height() - 4);
            painter->setRenderHint(QPainter::Antialiasing);  //抗锯齿
            painter->setRenderHints(QPainter::SmoothPixmapTransform);  //平滑像素图变换
            painter->drawPixmap(rect, fu);
            painter->restore();
            handled = true;
        }
        if (isZi) {
            painter->save();
            int l1[2] = { 0, 20 };
            rect = option.rect;
            int left = 0;
            left += rect.left();
            left += l1[isFu];
            rect.setLeft(left);
            rect.setTopLeft(QPoint(rect.x(), rect.y() + 2));
            rect.setWidth(16);
            rect.setHeight(option.rect.height() - 4);
            painter->setRenderHint(QPainter::Antialiasing);  //抗锯齿
            painter->setRenderHints(QPainter::SmoothPixmapTransform);  //平滑像素图变换
            painter->drawPixmap(rect, zi);
            painter->restore();
            handled = true;
        }
        if (isDong) {
            painter->save();
            rect = option.rect;
            int l1[2] = { 0, 20 };
            int l2[2] = { 0, 20 };
            int left = 0;
            left += rect.left();
            left += l1[isFu];
            left += l2[isZi];
            rect.setLeft(left);
            rect.setTopLeft(QPoint(rect.x(), rect.y() + 2));
            rect.setWidth(16);
            rect.setHeight(option.rect.height() - 4);
            painter->setRenderHint(QPainter::Antialiasing);  //抗锯齿
            painter->setRenderHints(QPainter::SmoothPixmapTransform);  //平滑像素图变换
            painter->drawPixmap(rect, dong);
            painter->restore();
            handled = true;
        }
        if (!handled) {
            QStyledItemDelegate::paint(painter, option, index);
        }
        break;
    default:
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
}
