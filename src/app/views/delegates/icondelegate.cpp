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

// 出发站/到达站两列的绘制完全一致，差别仅在"起/终点"图标是 start
// 还是 end，过站时都用 pass。index 的 DecorationRole 为 true 时画终点图标。
// 用 initStyleOption 之后的 opt：背景（含 BackgroundRole）与图标、文字同源。
void paintStationCell(QPainter *painter,
                      const QStyleOptionViewItem &opt,
                      const QModelIndex &index,
                      const QPixmap &terminalIcon,
                      const QPixmap &passIcon)
{
    paintItemBackground(painter, opt);

    const bool isTerminal = index.data(Qt::DecorationRole).toBool();
    const QString text = index.data(Qt::DisplayRole).toString();
    QRect rect = opt.rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);       // 抗锯齿
    painter->setRenderHints(QPainter::SmoothPixmapTransform); // 平滑像素图变换
    rect.setWidth(16);
    rect.setHeight(16);
    painter->drawPixmap(rect, isTerminal ? terminalIcon : passIcon);

    QColor textColor = index.data(Qt::ForegroundRole).value<QBrush>().color();
    if (opt.state & QStyle::State_Selected) {
        textColor = opt.palette.color(QPalette::HighlightedText);
    }
    QPen pen(QColor(Qt::black), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    pen.setColor(textColor);
    painter->setPen(pen);
    painter->setFont(index.data(Qt::FontRole).value<QFont>());
    const int width = opt.rect.width() - 18;
    const QString elided = QFontMetrics(painter->font())
                               .elidedText(text, Qt::ElideRight, qMax(0, width));
    rect = QRect(opt.rect.x() + 18, opt.rect.y(),
                 qMax(0, width), opt.rect.height());
    painter->drawText(rect, Qt::AlignCenter, elided);
    painter->restore();
}

// 在车次附加图标列的固定偏移处画一个 16x16 图标（上下各留 2px）。
// 偏移由前面已画的图标数量决定（每个图标占 20px，含 4px 间距）。
// 背景在这里绘制：只有第一个图标（offset 为 0）负责，避免后续背景覆盖已画的图标。
void paintBadge(QPainter *painter,
                const QStyleOptionViewItem &opt,
                const QPixmap &icon,
                int offset)
{
    if (offset == 0) {
        paintItemBackground(painter, opt);
    }

    painter->save();
    QRect rect = opt.rect;
    rect.setLeft(rect.left() + offset);
    rect.setTopLeft(QPoint(rect.x(), rect.y() + 2));
    rect.setWidth(16);
    rect.setHeight(opt.rect.height() - 4);
    painter->setRenderHint(QPainter::Antialiasing);       // 抗锯齿
    painter->setRenderHints(QPainter::SmoothPixmapTransform); // 平滑像素图变换
    painter->drawPixmap(rect, icon);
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
    bool handled = false;
    int type = 0;
    int spendDays;
    QString text;
    QRect rect;
    QPen pen(QColor(Qt::black), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

    switch (index.column()) {
    case EFROMSTATIONCOL:
        paintStationCell(painter, opt, index, start, pass);
        break;
    case ETOSTATIONCOL:
        paintStationCell(painter, opt, index, end, pass);
        break;
    case EARRIVETIMECOL:
        paintItemBackground(painter, opt);
        text = index.data(Qt::DisplayRole).toString();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHints(QPainter::SmoothPixmapTransform);
        pen.setColor(index.data(Qt::ForegroundRole).value<QBrush>().color());
        if (opt.state & QStyle::State_Selected) {
            pen.setColor(opt.palette.color(QPalette::HighlightedText));
        }
        painter->setPen(pen);
        painter->setFont(index.data(Qt::FontRole).value<QFont>());
        rect = painter->boundingRect(opt.rect.x(), opt.rect.y(),
                                     opt.rect.width(),
                                     opt.rect.height(), Qt::AlignCenter, text);
        painter->drawText(rect, text);

        spendDays = index.data(Qt::UserRole).toInt();
        if (spendDays > 0) {
            QFont font;
            font.setPointSize(7);
            painter->setFont(font);
            text = _("+%1").arg(spendDays);
            rect = painter->boundingRect(opt.rect.x() + opt.rect.width() - 18,
                                         opt.rect.y() - 5,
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
        // 有图标时走自绘分支（背景由 paintBadge 负责）；无图标时下面的
        // !handled 走基类绘制，背景已由 QStyledItemDelegate::paint 负责。
        if (isFu) {
            paintBadge(painter, opt, fu, 0);
            handled = true;
        }
        if (isZi) {
            paintBadge(painter, opt, zi, isFu ? 20 : 0);
            handled = true;
        }
        if (isDong) {
            paintBadge(painter, opt, dong, (isFu ? 20 : 0) + (isZi ? 20 : 0));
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
