#include "TitleBar.h"

#include "CornerPath.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QToolButton>

namespace {
// Windows 10/11 自带的 Segoe MDL2 Assets 字体图标
const QString kGlyphMinimize = QStringLiteral("\uE921");
const QString kGlyphMaximize = QStringLiteral("\uE922");
const QString kGlyphRestore  = QStringLiteral("\uE923");
const QString kGlyphClose    = QStringLiteral("\uE8BB");

constexpr int kButtonWidth = 46;   // 逻辑像素，和 Windows 10 标题栏按钮同宽

const QColor kPaper(0xf1, 0xef, 0xe8);          // 纸白底色
const QColor kGlassTint(0xf1, 0xef, 0xe8, 165); // 毛玻璃蒙层：纸白 + 约 65% 不透明度
const QColor kHairline(0xe1, 0xdc, 0xd0);       // 底部细分隔线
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

    m_minBtn = createButton(kGlyphMinimize, QStringLiteral("BtnMin"), QStringLiteral("最小化"));
    m_maxBtn = createButton(kGlyphMaximize, QStringLiteral("BtnMax"), QStringLiteral("最大化"));
    m_closeBtn = createButton(kGlyphClose, QStringLiteral("BtnClose"), QStringLiteral("关闭"));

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
    auto *btn = new QToolButton(this);
    btn->setObjectName(objectName);
    btn->setText(glyph);
    btn->setToolTip(toolTip);
    btn->setAccessibleName(toolTip);
    btn->setFixedSize(kButtonWidth, kHeight);
    btn->setFocusPolicy(Qt::NoFocus);
    return btn;
}

void TitleBar::setMaximized(bool maximized)
{
    m_maxBtn->setText(maximized ? kGlyphRestore : kGlyphMaximize);
    m_maxBtn->setToolTip(maximized ? QStringLiteral("还原") : QStringLiteral("最大化"));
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
        p.fillRect(rect(), kPaper);
    }

    // 2) 半透明纸白蒙层：底下的内容“透过来但看不清”，标题文字保持可读
    p.fillRect(rect(), kGlassTint);

    // 3) 底部 1px 细线（和下面内容的边界）
    p.setPen(kHairline);
    p.drawLine(0, height() - 1, width(), height() - 1);
}
