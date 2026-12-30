#pragma once

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QtGlobal>

/**
 * 全局动效参数（第 4 步「动效基础」）：
 * 整个应用的动画时长 / 缓动 / 颜色插值都从这里取，避免各处随手写魔法数字。
 * 后续页面切换、列表进场等动画也复用这里的 kFast / kNormal / kSlow 和缓动函数。
 */
namespace Motion {

// 时长（毫秒）
inline constexpr int kPress  = 90;    // 按钮按下 / 松开
inline constexpr int kFast   = 130;   // 按钮悬停、贴边时圆角 / 边距收敛、小状态变化
inline constexpr int kNormal = 180;   // 最大化 / 还原、后续页面切换
inline constexpr int kSlow   = 260;   // 大块内容进场（预留）

// 缓动函数：t ∈ [0,1]
inline qreal easeOutCubic(qreal t)
{
    t = qBound(0.0, t, 1.0);
    const qreal u = 1.0 - t;
    return 1.0 - u * u * u;
}

inline qreal easeInOutCubic(qreal t)
{
    t = qBound(0.0, t, 1.0);
    return t < 0.5 ? 4.0 * t * t * t : 1.0 - 8.0 * (1.0 - t) * (1.0 - t) * (1.0 - t);
}

// 数值线性插值
template <typename T>
inline T lerp(T a, T b, qreal t)
{
    return static_cast<T>(a + (b - a) * t);
}

inline QPointF lerp(const QPointF &a, const QPointF &b, qreal t)
{
    return QPointF(a.x() + (b.x() - a.x()) * t, a.y() + (b.y() - a.y()) * t);
}

inline QRectF lerp(const QRectF &a, const QRectF &b, qreal t)
{
    return QRectF(lerp(a.topLeft(), b.topLeft(), t), lerp(a.size(), b.size(), t));
}

// 颜色插值（按 RGBA 四个分量分别插值，用于按钮 hover / press 的颜色过渡）
inline QColor mixColor(const QColor &a, const QColor &b, qreal t)
{
    t = qBound(0.0, t, 1.0);
    return QColor::fromRgbF(
        a.redF()   + (b.redF()   - a.redF())   * t,
        a.greenF() + (b.greenF() - a.greenF()) * t,
        a.blueF()  + (b.blueF()  - a.blueF())  * t,
        a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

} // namespace Motion
