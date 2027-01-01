#include "TitleBar.h"

#include "CornerPath.h"
#include "Motion.h"
#include "Theme.h"

#include <QEasingCurve>
#include <QEnterEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVariantAnimation>
#include "L10n.h"

namespace {
// Windows 10/11 自带的 Segoe MDL2 Assets 字体图标
const QString kGlyphMinimize = QStringLiteral("\uE921");
const QString kGlyphMaximize = QStringLiteral("\uE922");
const QString kGlyphRestore  = QStringLiteral("\uE923");
const QString kGlyphClose    = QStringLiteral("\uE8BB");

constexpr int kButtonWidth = 46;   // 逻辑像素，和 Windows 10 标题栏按钮同宽

/**
 * 标题栏窗口按钮：背景（悬停 / 按下）和图标颜色自己画，
 * 用短动画在 透明 <-> 悬停 <-> 按下 之间过渡（时长、缓动统一来自 Motion.h）。
 * 关闭按钮悬停时渐变成警示红、图标渐变成白色。
 */
class WinButton : public QToolButton
{
public:
    WinButton(const QString &glyph, bool danger, QWidget *parent = nullptr)
        : QToolButton(parent), m_danger(danger)
    {
        setText(glyph);
        setFixedSize(kButtonWidth, TitleBar::kHeight);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover, true);

        m_hoverAnim = new QVariantAnimation(this);
        m_hoverAnim->setDuration(Motion::kFast);
        m_hoverAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_hoverAnim, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) { m_hover = v.toReal(); update(); });

        m_pressAnim = new QVariantAnimation(this);
        m_pressAnim->setDuration(Motion::kPress);
        m_pressAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_pressAnim, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) { m_press = v.toReal(); update(); });
    }

protected:
    void enterEvent(QEnterEvent *e) override
    {
        animateTo(m_hoverAnim, m_hover, 1.0);
        QToolButton::enterEvent(e);
    }

    void leaveEvent(QEvent *e) override
    {
        animateTo(m_hoverAnim, m_hover, 0.0);
        animateTo(m_pressAnim, m_press, 0.0);
        QToolButton::leaveEvent(e);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton)
            animateTo(m_pressAnim, m_press, 1.0);
        QToolButton::mousePressEvent(e);
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton)
            animateTo(m_pressAnim, m_press, 0.0);
        QToolButton::mouseReleaseEvent(e);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // 子控件不受 TitleBar::paintEvent 的圆角裁剪约束：关闭按钮紧贴窗口右上角，
        // 悬停红底必须同样裁到标题栏上圆角内，否则会把无边框窗口的圆角盖成直角。
        if (auto *bar = qobject_cast<TitleBar *>(parentWidget())) {
            const qreal tl = bar->cornerTopLeft();
            const qreal tr = bar->cornerTopRight();
            if (tl > 0.01 || tr > 0.01)
                p.setClipPath(roundedPath(QRectF(bar->rect()).translated(-pos()), tl, tr, 0, 0));
        }

        QColor glyph = Theme::ink();
        if (m_hover > 0.001) {
            if (m_danger) {
                // 关闭按钮：底色 红(悬停) -> 浅红(按下)，透明度随悬停进度淡入
                const QColor hover(0xe8, 0x11, 0x23);
                const QColor press(0xf1, 0x70, 0x7a);
                QColor bg = Motion::mixColor(hover, press, m_press);
                bg.setAlphaF(qBound(0.0, m_hover, 1.0));
                p.fillRect(rect(), bg);
                glyph = Motion::mixColor(Theme::ink(), QColor(Qt::white), m_hover);
            } else {
                // 最小化 / 最大化：墨色淡背景，按下更深一点
                const qreal alpha = qBound(0.0, m_hover, 1.0) * (0.08 + 0.08 * m_press);
                const QColor hoverBg = Theme::isDarkMode() ? QColor(238, 232, 220) : QColor(28, 26, 21);
                p.fillRect(rect(), QColor(hoverBg.red(), hoverBg.green(), hoverBg.blue(), qRound(alpha * 255.0)));
            }
        }

        QFont f(QStringLiteral("Segoe MDL2 Assets"));
        f.setPixelSize(10);
        p.setFont(f);
        p.setPen(glyph);
        p.drawText(rect(), Qt::AlignCenter, text());
    }

private:
    void animateTo(QVariantAnimation *anim, qreal &value, qreal target)
    {
        if (qAbs(value - target) < 0.001)
            return;
        anim->stop();
        anim->setStartValue(value);
        anim->setEndValue(target);
        anim->start();
    }

    bool m_danger = false;
    qreal m_hover = 0.0;
    qreal m_press = 0.0;
    QVariantAnimation *m_hoverAnim = nullptr;
    QVariantAnimation *m_pressAnim = nullptr;
};

} // namespace

TitleBar::TitleBar(const QString &title, QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TitleBar"));
    setFixedHeight(kHeight);

    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(14, 0, 0, 0);
    lay->setSpacing(0);

    m_title = new QLabel(title, this);
    m_title->setObjectName(QStringLiteral("TitleText"));
    lay->addWidget(m_title);
    lay->addStretch(1);

    m_minBtn = createButton(kGlyphMinimize, QStringLiteral("BtnMin"), L10n::ui(QStringLiteral("最小化")));
    m_maxBtn = createButton(kGlyphMaximize, QStringLiteral("BtnMax"), L10n::ui(QStringLiteral("最大化")));
    m_closeBtn = createButton(kGlyphClose, QStringLiteral("BtnClose"), L10n::ui(QStringLiteral("关闭")));

    lay->addWidget(m_minBtn);
    lay->addWidget(m_maxBtn);
    lay->addWidget(m_closeBtn);

    connect(m_minBtn, &QToolButton::clicked, this, &TitleBar::minimizeRequested);
    connect(m_maxBtn, &QToolButton::clicked, this, &TitleBar::maximizeToggleRequested);
    connect(m_closeBtn, &QToolButton::clicked, this, &TitleBar::closeRequested);
}

QToolButton *TitleBar::createButton(const QString &glyph, const QString &objectName,
                                    const QString &toolTip)
{
    auto *btn = new WinButton(glyph, objectName == QLatin1String("BtnClose"), this);
    btn->setObjectName(objectName);
    btn->setToolTip(toolTip);
    btn->setAccessibleName(toolTip);
    return btn;
}

void TitleBar::setMaximized(bool maximized)
{
    m_maxBtn->setText(maximized ? kGlyphRestore : kGlyphMaximize);
    m_maxBtn->setToolTip(maximized ? L10n::ui(QStringLiteral("还原")) : L10n::ui(QStringLiteral("最大化")));
}

void TitleBar::setBackdrop(const QImage &backdrop)
{
    m_backdrop = backdrop;
    update();   // 触发重绘
}

void TitleBar::setCornerRadii(qreal topLeft, qreal topRight)
{
    if (qFuzzyCompare(m_radiusTopLeft, topLeft) && qFuzzyCompare(m_radiusTopRight, topRight))
        return;
    m_radiusTopLeft = topLeft;
    m_radiusTopRight = topRight;
    update();
}

void TitleBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 只画在“上面两个角是圆角”的区域内：标题栏是盖在卡片顶部的子控件，
    // 不裁剪的话它的直角底图 / 蒙层会把卡片上面的圆角重新盖成直角
    p.setClipPath(roundedPath(QRectF(rect()), m_radiusTopLeft, m_radiusTopRight, 0, 0));

    // 1) 底层：内容区下方的模糊快照（没有快照时退回纯纸白）
    if (!m_backdrop.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(rect(), m_backdrop);
    } else {
        p.fillRect(rect(), Theme::paper());
    }

    // 2) 半透明纸白蒙层：底下的内容“透过来但看不清”，标题文字保持可读
    p.fillRect(rect(), Theme::glassTint());

    // 3) 底部 1px 细线（和下面内容的边界）
    p.setPen(Theme::hairline());
    p.drawLine(0, height() - 1, width(), height() - 1);
}
