#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QString>

/**
 * Windows 10/11 自带的 Segoe MDL2 Assets 字体图标：
 * 只需要一个字符码就能画出线条图标，不用引入图片资源或图标库。
 * 这里集中放用到的字符码和“字符 -> QIcon”的小工具。
 */
namespace Glyphs {

inline const QString Menu      = QStringLiteral("\uE700");   // 三道杠
inline const QString Read      = QStringLiteral("\uE82D");   // 阅读
inline const QString Shelf     = QStringLiteral("\uE8F1");   // 书架（Library）
inline const QString Settings  = QStringLiteral("\uE713");   // 设置
inline const QString Search    = QStringLiteral("\uE721");   // 搜索
inline const QString Import    = QStringLiteral("\uE8E5");   // 导入（打开文件）
inline const QString Continue  = QStringLiteral("\uE768");   // 继续阅读（播放）
inline const QString WantRead  = QStringLiteral("\uE734");   // 添加待读（星标）
inline const QString Grid      = QStringLiteral("\uE80A");   // 网格视图
inline const QString List      = QStringLiteral("\uE8FD");   // 列表视图
inline const QString Sort      = QStringLiteral("\uE8CB");   // 排序
inline const QString Filter    = QStringLiteral("\uE71C");   // 筛选
inline const QString Language  = QStringLiteral("\uE774");   // 语言 / 简繁
inline const QString Back      = QStringLiteral("\uE72B");   // 返回（左上箭头）
inline const QString Edit      = QStringLiteral("\uE70F");   // 编辑（铅笔）
inline const QString Add       = QStringLiteral("\uE710");   // 添加（加号）

/**
 * 把字体图标字符渲染成 QIcon。
 * 以 2 倍分辨率绘制再交给 Qt 缩放，高分屏下边缘不糊。
 */
inline QIcon makeIcon(const QString &glyph, const QColor &color, int pixelSize = 14)
{
    constexpr qreal kScale = 2.0;
    const int side = qRound((pixelSize + 8) * kScale);
    QPixmap pm(side, side);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        QFont f(QStringLiteral("Segoe MDL2 Assets"));
        f.setPixelSize(qRound(pixelSize * kScale));
        p.setFont(f);
        p.setPen(color);
        p.drawText(QRect(0, 0, side, side), Qt::AlignCenter, glyph);
    }
    pm.setDevicePixelRatio(kScale);
    return QIcon(pm);
}

} // namespace Glyphs
