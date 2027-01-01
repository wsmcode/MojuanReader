#include "CoverPlaceholder.h"

#include "CornerPath.h"
#include "Theme.h"

#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include "L10n.h"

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
    m_scaledCover = QPixmap();
    m_scaledFor = QSize();
    m_scaledSource = 0;
    update();
}

const QPixmap &CoverPlaceholder::scaledCover() const
{
    if (m_cover.isNull())
        return m_scaledCover;
    const QSize target = size();
    const qint64 sourceKey = m_cover.cacheKey();
    if (m_scaledCover.isNull() || m_scaledFor != target || m_scaledSource != sourceKey) {
        m_scaledCover = m_cover.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_scaledFor = target;
        m_scaledSource = sourceKey;
    }
    return m_scaledCover;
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

    // 圆角半径：按控件短边取一个温和的圆角
    const qreal radius = qBound<qreal>(3.0, qMin(width(), height()) * 0.05, 8.0);

    // 隐私模式：不暴露真实封面、也不画书名文字，只显示带锁的纯色占位块
    if (Theme::privacyEnabled()) {
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.fillPath(roundedPath(r, radius, radius, radius, radius), Theme::wash());
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Theme::hairline(), 1.0));
        p.drawPath(roundedPath(r, radius, radius, radius, radius));

        const qreal shortSide = qMin<qreal>(width(), height());
        const qreal bodyW = qBound<qreal>(10.0, shortSide * 0.34, 28.0);
        const qreal bodyH = bodyW * 0.76;
        const QPointF c(width() / 2.0, height() / 2.0);
        const QRectF body(c.x() - bodyW / 2.0, c.y() - bodyH / 2.0 + bodyH * 0.18, bodyW, bodyH);
        QPen pen(Theme::muted(), qMax<qreal>(1.3, shortSide * 0.035));
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        // 锁梁
        const qreal shackleR = bodyW * 0.30;
        QRectF shackle(body.center().x() - shackleR, body.top() - shackleR * 1.15,
                       shackleR * 2.0, shackleR * 2.0);
        QPainterPath arc;
        arc.moveTo(shackle.left(), shackle.center().y() + shackleR * 0.35);
        arc.lineTo(shackle.left(), shackle.center().y());
        arc.arcTo(shackle, 180.0, -180.0);
        arc.lineTo(shackle.right(), shackle.center().y() + shackleR * 0.35);
        p.drawPath(arc);
        // 锁身
        p.setBrush(Theme::hairline());
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(body, bodyW * 0.16, bodyW * 0.16);
        if (shortSide >= 56) {
            QFont f(QStringLiteral("Microsoft YaHei UI"));
            f.setPixelSize(qBound(9, int(shortSide * 0.115), 12));
            p.setFont(f);
            p.setPen(Theme::muted());
            p.drawText(QRectF(0, body.bottom() + 5, width(), shortSide * 0.18),
                       Qt::AlignHCenter | Qt::AlignTop, L10n::ui(QStringLiteral("已隐藏")));
        }
        return;
    }

    if (!m_cover.isNull()) {
        // 真实封面：完整等比居中显示，不裁切；填不满的地方不铺底色，保持透明，
        // 让下面的纸白 / 卡片背景自然透出来，避免出现额外白边
        const QPixmap &scaled = scaledCover();
        const QRectF target((width() - scaled.width()) / 2.0,
                            (height() - scaled.height()) / 2.0,
                            scaled.width(), scaled.height());
        p.setClipPath(roundedPath(target, radius, radius, radius, radius));
        p.drawPixmap(target.topLeft(), scaled);

        // 只给封面图本身描一圈细线，透明留边区域不画框
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Theme::hairline(), 1.0));
        p.drawPath(roundedPath(target.adjusted(0.5, 0.5, -0.5, -0.5),
                               radius, radius, radius, radius));
        return;
    }

    p.setClipPath(roundedPath(QRectF(rect()), radius, radius, radius, radius));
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
    base.setColorAt(1.0, Theme::card());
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
    p.setPen(Theme::ink());

    const int hPad = qMax(4, int(width() * 0.12));
    QRect textRect = rect().adjusted(hPad, hPad, -hPad, -hPad);
    p.drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap, m_title);
}
