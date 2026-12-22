#ifndef ICONDELEGATE_H
#define ICONDELEGATE_H

#include <QFont>
#include <QPixmap>
#include <QStyledItemDelegate>

// 图标 + 文字混排的表格列代理。实现见 icondelegate.cpp：这里只放声明，
// 免得每个包含它的编译单元都编译一遍 paint()。
class IconDelegate : public QStyledItemDelegate
{
public:
    explicit IconDelegate(QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

private:
    QPixmap fu;
    QPixmap zi;
    QPixmap dong;
    QPixmap start;
    QPixmap pass;
    QPixmap end;
    // 跨天 +N 角标字体缓存：paint 是 const，故 mutable；单独记像素字号作 key。
    mutable QFont m_smallFontCache;
    mutable int m_smallFontPx = -1;
};

#endif // ICONDELEGATE_H
