#ifndef APP_VIEWS_WIDGETS_DPIAWARE_H
#define APP_VIEWS_WIDGETS_DPIAWARE_H

#include <QFile>
#include <QIcon>
#include <QWidget>
#include <QPixmap>
#include <QString>

namespace app {

// I85：按控件 DPR 把逻辑尺寸换算成物理像素（纯函数，便于单测）。
// ratio <= 0 时按 1x 处理；最小 1px，避免异常缩放下崩溃。
inline int dpiClampPixelSize(int logicalSize, qreal ratio)
{
    const qreal safeRatio = ratio > 0 ? ratio : 1.0;
    return qMax(1, qRound(qMax(1, logicalSize) * safeRatio));
}

// I85：@2x 资源与 1x 资源同时注册到 QIcon，让 QIcon 在 150%/200% 缩放时
// 优先选高分辨率位图，而不是把 32x32 原图拉伸发虚。
inline QIcon dpiAwareIcon(const QString &path, int logicalSize)
{
    QIcon icon;
    if (path.isEmpty()) {
        return icon;
    }
    const int dot = path.lastIndexOf(QLatin1Char('.'));
    QString hiPath = path;
    if (dot > 0) {
        hiPath = path.left(dot) + QStringLiteral("@2x") + path.mid(dot);
    }
    icon.addFile(path, QSize(logicalSize, logicalSize));
    if (hiPath != path && QFile::exists(hiPath)) {
        icon.addFile(hiPath, QSize(logicalSize * 2, logicalSize * 2));
    }
    return icon;
}

inline QPixmap dpiAwarePixmap(const QString &path, const QWidget *widget, int logicalSize)
{
    const qreal ratio = widget != nullptr && widget->devicePixelRatioF() > 0
        ? widget->devicePixelRatioF() : 1.0;
    const int pixelSize = dpiClampPixelSize(logicalSize, ratio);
    QPixmap px = dpiAwareIcon(path, logicalSize)
                     .pixmap(QSize(pixelSize, pixelSize), QIcon::Normal, QIcon::Off);
    px.setDevicePixelRatio(ratio);
    return px;
}

} // namespace app

#endif // APP_VIEWS_WIDGETS_DPIAWARE_H
