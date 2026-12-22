#include "app/views/delegates/icondelegate.h"
#include "app/views/traintablecolumn.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"

#include <QApplication>
#include <QtGlobal>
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
    // 图标 16x16 垂直居中，不再从单元格顶部起画。
    rect.setY(rect.y() + (rect.height() - 16) / 2);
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
    rect.setWidth(16);
    // 徽标固定 16x16 并垂直居中，不再随行高拉伸成 16x26。
    rect.setY(rect.y() + (rect.height() - 16) / 2);
    rect.setHeight(16);
    painter->setRenderHint(QPainter::Antialiasing);       // 抗锯齿
    painter->setRenderHints(QPainter::SmoothPixmapTransform); // 平滑像素图变换
    painter->drawPixmap(rect, icon);
    painter->restore();
}

} // namespace

namespace {
// #20：QPixmap::scaled 返回新对象，原地调用不会改变原图——旧代码把返回值
// 丢掉，start/pass/end 实际仍是原始尺寸。按设备像素比预缩放并保存返回值，
// 绘制时不再逐格重复缩放；同时对 fu/zi/dong 也统一预缩放。
QPixmap loadScaledIcon(const QString &path, int logicalSize)
{
    QPixmap pixmap;
    pixmap.load(path);
    if (pixmap.isNull()) {
        return pixmap;
    }
    const qreal ratio = pixmap.devicePixelRatioF() > 0 ? pixmap.devicePixelRatioF() : 1.0;
    const int pixelSize = qRound(logicalSize * ratio);
    pixmap = pixmap.scaled(pixelSize, pixelSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}
} // namespace

IconDelegate::IconDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
    fu = loadScaledIcon(_(":/icon/images/fu.ico"), 16);
    zi = loadScaledIcon(_(":/icon/images/zi.ico"), 16);
    dong = loadScaledIcon(_(":/icon/images/dong.ico"), 16);
    start = loadScaledIcon(_(":/icon/images/start.ico"), 16);
    pass = loadScaledIcon(_(":/icon/images/pass.ico"), 16);
    end = loadScaledIcon(_(":/icon/images/end.ico"), 16);
}

void IconDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    // #20：initStyleOption 只在真正自绘的列里做。旧代码在 switch 前无条件调用，
    // 而 EOTHERCOL 无徽标列与 default 列又用原始 option 走基类 paint——基类会
    // 再 initStyleOption 一遍。走基类的分支现在完全不初始化，去掉重复。
    const int column = index.column();
    bool isFu = false;
    bool isZi = false;
    bool isDong = false;
    if (column == EOTHERCOL) {
        const int type = index.data(Qt::UserRole).toInt();
        isFu = ISFUXING(type);
        isZi = ISZINENG(type);
        isDong = ISDONGGAN(type);
        if (!isFu && !isZi && !isDong) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
    } else if (column != EFROMSTATIONCOL && column != ETOSTATIONCOL
               && column != EARRIVETIMECOL) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);

    QString text;
    QRect rect;
    QPen pen(QColor(Qt::black), 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

    switch (column) {
    case EFROMSTATIONCOL:
        paintStationCell(painter, opt, index, start, pass);
        break;
    case ETOSTATIONCOL:
        paintStationCell(painter, opt, index, end, pass);
        break;
    case EARRIVETIMECOL: {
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

        const int spendDays = index.data(Qt::UserRole).toInt();
        if (spendDays > 0) {
            // 跨天角标跟随表格字体，仅把字号压到约 7pt 并缓存，避免每行构造。
            // 用 opt.font 的 family 而非独立默认字体，DPI/字体切换时与表格一致。
            const int smallPx = qMax(7, QFontMetrics(opt.font).height() * 2 / 3);
            if (m_smallFontPx != smallPx) {
                QFont font = opt.font;
                font.setPixelSize(smallPx);
                m_smallFontCache = font;
                m_smallFontPx = smallPx;
            }
            painter->setFont(m_smallFontCache);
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
    }
    case EOTHERCOL:
        // 有图标时走自绘分支（背景由 paintBadge 负责）；无图标列已在上面走基类。
        if (isFu) {
            paintBadge(painter, opt, fu, 0);
        }
        if (isZi) {
            paintBadge(painter, opt, zi, isFu ? 20 : 0);
        }
        if (isDong) {
            paintBadge(painter, opt, dong, (isFu ? 20 : 0) + (isZi ? 20 : 0));
        }
        break;
    default:
        break;
    }
}
