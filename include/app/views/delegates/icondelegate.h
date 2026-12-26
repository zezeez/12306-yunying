#ifndef ICONDELEGATE_H
#define ICONDELEGATE_H

#include <QFont>
#include <QIcon>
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
    // M33：绘制时按控件当前 DPR 刷新缓存（只在 DPR 变化时重取图，普通每格 paint 零分配），
    // 避免缓存固定 1x 位图导致高 DPI 模糊，也避免逐格 setDevicePixelRatio 触发分离拷贝。
    void ensureIconsForDpi(qreal dpr) const;

    QIcon m_fuIcon, m_ziIcon, m_dongIcon, m_startIcon, m_passIcon, m_endIcon;
    mutable qreal m_iconDpi = 0;
    mutable QPixmap m_fuPm, m_ziPm, m_dongPm, m_startPm, m_passPm, m_endPm;
    // 跨天 +N 角标字体缓存：paint 是 const，故 mutable；单独记像素字号作 key。
    mutable QFont m_smallFontCache;
    mutable int m_smallFontPx = -1;
};

#endif // ICONDELEGATE_H
