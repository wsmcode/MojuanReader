#pragma once

#include <QPainterPath>
#include <QRectF>
#include <QtMath>

/**
 * 构造“四个角可以分别指定半径”的圆角矩形路径。
 * 顺序：tl 左上 / tr 右上 / br 右下 / bl 左下（半径 <= 0 的角就是直角）。
 *
 * Qt 自带的 QPainterPath::addRoundedRect 四个角只能同一个半径；
 * 我们需要“贴屏幕边的角是直角、其他角是圆角”，所以自己拼四个弧：
 * arcTo 的矩形是“整圆的外接矩形”，角度按数学课方向（0°=右，90°=上，逆时针为正），
 * 所以顺时针走一个角用 sweep = -90°。
 */
inline QPainterPath roundedPath(const QRectF &r, qreal tl, qreal tr, qreal br, qreal bl)
{
    QPainterPath path;
    if (r.isEmpty())
        return path;

    const qreal maxR = qMin(r.width(), r.height()) / 2.0;
    tl = qBound<qreal>(0.0, tl, maxR);
    tr = qBound<qreal>(0.0, tr, maxR);
    br = qBound<qreal>(0.0, br, maxR);
    bl = qBound<qreal>(0.0, bl, maxR);

    path.moveTo(r.left() + tl, r.top());

    // 上边 -> 右上角 -> 右边
    path.lineTo(r.right() - tr, r.top());
    if (tr > 0)
        path.arcTo(QRectF(r.right() - 2 * tr, r.top(), 2 * tr, 2 * tr), 90, -90);
    path.lineTo(r.right(), r.bottom() - br);

    // 右下角
    if (br > 0)
        path.arcTo(QRectF(r.right() - 2 * br, r.bottom() - 2 * br, 2 * br, 2 * br), 0, -90);
    path.lineTo(r.left() + bl, r.bottom());

    // 左下角
    if (bl > 0)
        path.arcTo(QRectF(r.left(), r.bottom() - 2 * bl, 2 * bl, 2 * bl), 270, -90);
    path.lineTo(r.left(), r.top() + tl);

    // 左上角
    if (tl > 0)
        path.arcTo(QRectF(r.left(), r.top(), 2 * tl, 2 * tl), 180, -90);

    path.closeSubpath();
    return path;
}
