#include "SideBar.h"

#include "Glyphs.h"
#include "Motion.h"
#include "Theme.h"
#include "TitleBar.h"

#include <QEasingCurve>
#include <QFont>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <functional>
#include "L10n.h"

constexpr int kButtonWidth = 60;   // 按钮固定宽度（导航栏 76 - 左右各 8）

/**
 * 导航按钮：图标在上、文字在下（溢出菜单按钮只有图标）。
 * 自己绘制背景 / 指示条 / 图标 / 文字，hover 与选中用短动画过渡，
 * 和标题栏的 WinButton 一个思路：只刷新按钮自己的小区域。
 */
class NavButton : public QWidget
{
public:
    NavButton(const QString &glyph, const QString &text, QWidget *parent = nullptr)
        : QWidget(parent), m_glyph(glyph), m_text(text)
    {
        setFixedSize(kButtonWidth, text.isEmpty() ? 42 : 62);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover, true);
        setToolTip(text);

        m_hoverAnim = new QVariantAnimation(this);
        m_hoverAnim->setDuration(Motion::kFast);
        m_hoverAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_hoverAnim, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) { m_hover = v.toReal(); update(); });

        m_selectAnim = new QVariantAnimation(this);
        m_selectAnim->setDuration(Motion::kFast);
        m_selectAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(m_selectAnim, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) { m_selected = v.toReal(); update(); });
    }

    void setSelected(bool selected, bool animate)
    {
        m_isSelected = selected;
        const qreal target = selected ? 1.0 : 0.0;
        if (!animate || qAbs(m_selected - target) < 0.001) {
            m_selectAnim->stop();
            m_selected = target;
            update();
            return;
        }
        animateTo(m_selectAnim, m_selected, target);
    }

    bool isSelected() const { return m_isSelected; }

    // 点击回调（这个类是 .cpp 内部的小控件，不用 Qt 信号槽，直接存一个函数）
    std::function<void()> onClick;

protected:
    void enterEvent(QEnterEvent *e) override
    {
        animateTo(m_hoverAnim, m_hover, 1.0);
        QWidget::enterEvent(e);
    }

    void leaveEvent(QEvent *e) override
    {
        animateTo(m_hoverAnim, m_hover, 0.0);
        QWidget::leaveEvent(e);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton)
            m_pressed = true;
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && m_pressed) {
            m_pressed = false;
            if (rect().contains(e->position().toPoint()) && onClick)
                onClick();
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const qreal s = qBound(0.0, m_selected, 1.0);   // 选中进度
        const qreal h = qBound(0.0, m_hover, 1.0);      // 悬停进度

        // 1) 背景：悬停时一点点墨色；选中时淡赭石
        const QRectF bg = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
        if (h > 0.001) {
            QColor c(28, 26, 21, int((m_pressed ? 0.09 : 0.055) * h * 255));
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(bg, 12, 12);
        }
        if (s > 0.001) {
            QColor soft = Theme::accentSoft();
            soft.setAlphaF(s);
            p.setPen(Qt::NoPen);
            p.setBrush(soft);
            p.drawRoundedRect(bg, 12, 12);
        }

        // 2) 左侧竖条指示器（只在选中时出现）
        if (s > 0.001) {
            QColor bar = Theme::accent();
            bar.setAlphaF(s);
            p.setPen(Qt::NoPen);
            p.setBrush(bar);
            const qreal barH = 18.0 * s;
            p.drawRoundedRect(QRectF(2.0, (height() - barH) / 2.0, 3.0, barH), 1.5, 1.5);
        }

        // 3) 图标
        const QColor idle(0x8c, 0x85, 0x78);
        const QColor hoverInk(0x4a, 0x45, 0x3b);
        QColor fg = Motion::mixColor(idle, hoverInk, h);
        fg = Motion::mixColor(fg, Theme::accent(), s);

        QFont iconFont(QStringLiteral("Segoe MDL2 Assets"));
        iconFont.setPixelSize(18);
        p.setFont(iconFont);
        p.setPen(fg);
        if (m_text.isEmpty()) {
            p.drawText(rect(), Qt::AlignCenter, m_glyph);
            return;
        }
        p.drawText(QRect(0, 9, width(), 22), Qt::AlignCenter, m_glyph);

        // 4) 文字
        QFont textFont(QStringLiteral("Microsoft YaHei UI"));
        textFont.setPixelSize(11);
        textFont.setWeight(s > 0.5 ? QFont::DemiBold : QFont::Normal);
        p.setFont(textFont);
        p.setPen(fg);
        p.drawText(QRect(0, 34, width(), 18), Qt::AlignCenter, m_text);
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

    QString m_glyph;
    QString m_text;
    bool m_isSelected = false;
    bool m_pressed = false;
    qreal m_hover = 0.0;
    qreal m_selected = 0.0;
    QVariantAnimation *m_hoverAnim = nullptr;
    QVariantAnimation *m_selectAnim = nullptr;
};

SideBar::SideBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("SideBar"));
    setFixedWidth(kWidth);

    auto *lay = new QVBoxLayout(this);
    // 顶部留出吸顶标题栏的高度；左右 (76-60)/2 = 8 让按钮居中
    lay->setContentsMargins(8, TitleBar::kHeight + 8, 8, 14);
    lay->setSpacing(6);

    m_menuBtn = new NavButton(Glyphs::Menu, QString(), this);
    m_menuBtn->setToolTip(L10n::ui(QStringLiteral("更多")));
    lay->addWidget(m_menuBtn, 0, Qt::AlignHCenter);
    lay->addSpacing(4);

    m_readBtn = new NavButton(Glyphs::Read, L10n::ui(QStringLiteral("阅读")), this);
    m_shelfBtn = new NavButton(Glyphs::Shelf, L10n::ui(QStringLiteral("书架")), this);
    m_settingsBtn = new NavButton(Glyphs::Settings, L10n::ui(QStringLiteral("设置")), this);

    lay->addWidget(m_readBtn, 0, Qt::AlignHCenter);
    lay->addWidget(m_shelfBtn, 0, Qt::AlignHCenter);
    lay->addStretch(1);
    lay->addWidget(m_settingsBtn, 0, Qt::AlignHCenter);

    m_navButtons = { m_readBtn, m_shelfBtn, m_settingsBtn };

    m_menuBtn->onClick = [this] {
        emit menuRequested(mapToGlobal(QPoint(width(), m_menuBtn->y())));
    };
    m_readBtn->onClick = [this] { emit pageRequested(0); };
    m_shelfBtn->onClick = [this] { emit pageRequested(1); };
    m_settingsBtn->onClick = [this] { emit pageRequested(2); };

    setCurrentIndex(0);
}

void SideBar::setCurrentIndex(int index)
{
    for (int i = 0; i < m_navButtons.size(); ++i)
        m_navButtons[i]->setSelected(i == index, true);
}

void SideBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    // 导航栏本身透明（纸白由 FramelessWindow 的圆角卡片统一画），只画右侧细分隔线
    QPainter p(this);
    p.setPen(Theme::hairline());
    p.drawLine(width() - 1, TitleBar::kHeight, width() - 1, height());
}
