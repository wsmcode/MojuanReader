#include "CoverPlaceholder.h"

#include "CornerPath.h"
#include "Theme.h"

#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

namespace {

// 三种很淡的暖色起点（都偏纸感，不抢眼）：渐变到纸白
struct Tint { int r, g, b; };
const Tint kTints[] = {
    { 0xe7, 0xdc, 0xc9 },   // 暖米
    { 0xe6, 0xd6, 0xc8 },   // 淡陶
    { 0xe2, 0xdc, 0xcb },   // 淡亚麻
};

} // namespace

CoverPlaceholder::CoverPlaceholder(const QString &title, QWidget *parent)
    : QWidget(parent), m_title(title)
{
    // 用简单稳定的字符串散列挑色调，同一个标题每次颜色一样
    uint h = 0;
    for (const QChar &c : title)
        h = h * 31 + c.unicode();
    m_tintIndex = int(h % 3);
    // 横向可扩展（书架网格里铺满整列），纵向固定；具体尺寸由父布局 / setFixedSize 决定
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CoverPlaceholder::setTitle(const QString &title)
{
    m_title = title;
    update();
}

void CoverPlaceholder::setCoverPixmap(const QPixmap &pixmap)
{
    m_cover = pixmap;
    update();
}

void CoverPlaceholder::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    if (width() <= 0 || height() <= 0)
        return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    // 圆角裁剪
    const qreal radius = qBound<qreal>(3.0, qMin(width(), height()) * 0.05, 8.0);
    p.setClipPath(roundedPath(QRectF(rect()), radius, radius, radius, radius));

    if (!m_cover.isNull()) {
        // 真实封面：完整等比显示，居中留边，不裁掉任何一部分（不同原图比例都保证整张可见）
        p.fillRect(rect(), Theme::kCard);
        const QPixmap scaled = m_cover.scaled(size(), Qt::KeepAspectRatio,
                                              Qt::SmoothTransformation);
        const int x = (width() - scaled.width()) / 2;
        const int y = (height() - scaled.height()) / 2;
        p.drawPixmap(x, y, scaled);

        // 细线描边，浅色封面和纸白底之间也有边界
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Theme::kHairline, 1.0));
        p.drawPath(roundedPath(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
                               radius, radius, radius, radius));
        return;
    }

    paintPlaceholder(p, radius);
}

void CoverPlaceholder::paintPlaceholder(QPainter &p, qreal radius)
{
    Q_UNUSED(radius)
    // 1) 底色：暖调淡色 -> 纸白
    const Tint &t = kTints[m_tintIndex];
    QLinearGradient base(0, 0, 0, height());
    base.setColorAt(0.0, QColor(t.r, t.g, t.b));
    base.setColorAt(0.62, QColor(0xf0, 0xec, 0xe2));
    base.setColorAt(1.0, Theme::kCard);
    p.fillRect(rect(), base);

    // 2) 底部纸白淡出：让下半部分“化”进纸白里
    QLinearGradient fade(0, height() * 0.45, 0, height());
    fade.setColorAt(0.0, QColor(251, 250, 246, 0));
    fade.setColorAt(1.0, QColor(251, 250, 246, 170));
    p.fillRect(rect(), fade);

    // 3) 居中大字（宋体更有书卷气；小封面自动用更小的字号）
    QFont f(QStringLiteral("SimSun"));
    const qreal shortSide = qMin<qreal>(width() * 1.25, height());
    f.setPixelSize(qBound(9, int(shortSide * 0.21), 26));
    f.setBold(true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, qMax<qreal>(1.0, shortSide * 0.012));
    p.setFont(f);
    p.setPen(Theme::kInk);

    const int hPad = qMax(4, int(width() * 0.12));
    QRect textRect = rect().adjusted(hPad, hPad, -hPad, -hPad);
    p.drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap, m_title);
}
