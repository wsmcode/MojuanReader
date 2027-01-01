#include "TopBar.h"

#include "Glyphs.h"
#include "Motion.h"
#include "Theme.h"

#include <QEasingCurve>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPainter>
#include <QToolButton>
#include <QVariantAnimation>
#include "L10n.h"

namespace {

struct ToolDef {
    QString glyph;
    QString text;
    QString id;
    bool primary = false;
};

QList<ToolDef> toolsForPage(int page)
{
    if (page == 0) {   // 阅读页
        return {
            { Glyphs::Import,   L10n::ui(QStringLiteral("导入")),     QStringLiteral("import"),   true  },
            { Glyphs::Continue, L10n::ui(QStringLiteral("继续阅读")), QStringLiteral("continue"), false },
            { Glyphs::WantRead, L10n::ui(QStringLiteral("添加待读")), QStringLiteral("want_read"), false },
        };
    }
    if (page == 1) {   // 书架页
        return {
            { Glyphs::Import, L10n::ui(QStringLiteral("导入")), QStringLiteral("import"), true  },
            { Glyphs::Grid,   L10n::ui(QStringLiteral("网格")), QStringLiteral("view_grid"), false },
            { Glyphs::List,   L10n::ui(QStringLiteral("列表")), QStringLiteral("view_list"), false },
            { Glyphs::Sort,     L10n::ui(QStringLiteral("排序")),     QStringLiteral("sort"), false },
            { Glyphs::Filter,   L10n::ui(QStringLiteral("筛选")),     QStringLiteral("filter"), false },
            { Glyphs::Language, L10n::ui(QStringLiteral("简繁")),     QStringLiteral("convert_script"), false },
            { Glyphs::Edit,     L10n::ui(QStringLiteral("批量编辑")), QStringLiteral("batch_edit"), false },
            { Glyphs::List,     L10n::ui(QStringLiteral("分集管理")), QStringLiteral("episode_manage"), false },
        };
    }
    if (page == 3) {   // 简介页（当前页模式）：只留“返回书架”
        return {
            { Glyphs::Back, L10n::ui(QStringLiteral("返回书架")), QStringLiteral("detail_back"), false },
        };
    }
    return {};         // 设置页：暂时没有工具，只保留右侧搜索
}

QString searchPlaceholderForPage(int page)
{
    switch (page) {
    case 0:  return L10n::ui(QStringLiteral("搜索阅读记录"));
    case 1:  return L10n::ui(QStringLiteral("搜索书名、作者、标签"));
    default: return L10n::ui(QStringLiteral("搜索设置项"));
    }
}

} // namespace

TopBar::TopBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TopBar"));
    setFixedHeight(kHeight);

    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(26, 0, 18, 0);
    lay->setSpacing(6);

    // 左侧：常用工具（切换页面时重建）
    m_toolsLayout = new QHBoxLayout;
    m_toolsLayout->setContentsMargins(0, 0, 0, 0);
    m_toolsLayout->setSpacing(4);
    lay->addLayout(m_toolsLayout);
    lay->addStretch(1);

    // 右侧：搜索框（默认宽 0 隐藏）+ 搜索按钮
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setObjectName(QStringLiteral("SearchEdit"));
    m_searchEdit->setFixedHeight(28);
    m_searchEdit->setFixedWidth(0);
    m_searchEdit->setVisible(false);
    m_searchEdit->setClearButtonEnabled(false);
    lay->addWidget(m_searchEdit);

    m_searchBtn = new QToolButton(this);
    m_searchBtn->setObjectName(QStringLiteral("SearchBtn"));
    m_searchBtn->setFixedSize(32, 28);
    m_searchBtn->setIcon(Glyphs::makeIcon(Glyphs::Search, Theme::inkSoft(), 14));
    m_searchBtn->setIconSize(QSize(16, 16));
    m_searchBtn->setCursor(Qt::PointingHandCursor);
    m_searchBtn->setToolTip(L10n::ui(QStringLiteral("搜索")));
    m_searchBtn->setFocusPolicy(Qt::NoFocus);
    lay->addWidget(m_searchBtn);

    connect(m_searchBtn, &QToolButton::clicked, this, &TopBar::toggleSearch);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &TopBar::searchTextChanged);

    // 搜索框宽度动画：只改工具栏内部一个小控件的宽度，开销可以忽略
    // （用 QVariantAnimation 逐帧 setFixedWidth：布局会严格按这个宽度排，
    //   如果只约束 maximumWidth，布局会按 sizeHint 给宽，展开后不是目标宽度）
    m_searchAnim = new QVariantAnimation(this);
    m_searchAnim->setDuration(Motion::kFast);
    m_searchAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_searchAnim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &v) { m_searchEdit->setFixedWidth(qRound(v.toReal())); });
    connect(m_searchAnim, &QVariantAnimation::finished, this, [this] {
        if (m_searchEdit->width() <= 0)
            m_searchEdit->setVisible(false);
    });

    setPage(0);
}

void TopBar::setPage(int page)
{
    const int oldPage = m_page;
    m_page = page;
    rebuildTools(page);
    m_searchEdit->setPlaceholderText(searchPlaceholderForPage(page));

    // 简介页（3）只是书架的一个子页面：来回切换时保留搜索词和搜索框展开状态，
    // 这样从简介返回书架后，原来的搜索结果和输入框都还在。
    if (page == 3) {
        m_searchAnim->stop();
        m_savedSearchWidth = m_searchEdit->width();
        m_searchEdit->setVisible(false);
        m_searchBtn->setVisible(false);
        update();
        return;
    }
    m_searchBtn->setVisible(true);
    if (oldPage == 3 && page == 1) {
        if (m_savedSearchWidth > 0) {
            m_searchEdit->setFixedWidth(m_savedSearchWidth);
            m_searchEdit->setVisible(true);
        }
        update();
        return;
    }

    // 其他页面切换时把搜索框收起来，避免书架搜索词带到阅读 / 设置页面
    if (m_searchEdit->width() > 0 || m_searchEdit->isVisible()) {
        m_searchAnim->stop();
        m_searchEdit->setFixedWidth(0);
        m_searchEdit->setVisible(false);
        m_searchEdit->clear();
    }
    update();
}

void TopBar::rebuildTools(int page)
{
    // 清掉旧页面的工具按钮
    while (QLayoutItem *item = m_toolsLayout->takeAt(0)) {
        if (QWidget *w = item->widget())
            w->deleteLater();
        delete item;
    }
    // 立即把旧按钮从父控件上摘掉，避免 deleteLater 之前还叠在新按钮位置上
    for (QToolButton *b : std::as_const(m_toolButtons))
        b->hide();
    const auto oldButtons = findChildren<QToolButton *>(QStringLiteral("ToolBtn"), Qt::FindDirectChildrenOnly);
    for (QToolButton *b : oldButtons)
        b->hide();
    m_toolButtons.clear();

    for (const ToolDef &def : toolsForPage(page)) {
        auto *btn = new QToolButton(this);
        btn->setObjectName(def.primary ? QStringLiteral("PrimaryToolBtn") : QStringLiteral("ToolBtn"));
        btn->setText(QStringLiteral(" ") + def.text);
        const QColor iconColor = def.primary ? Theme::card() : Theme::inkSoft();
        btn->setIcon(Glyphs::makeIcon(def.glyph, iconColor, 13));
        btn->setIconSize(QSize(15, 15));
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setFixedHeight(30);
        const QString id = def.id;
        if (id == QLatin1String("view_grid") || id == QLatin1String("view_list")
                || id == QLatin1String("batch_edit")) {
            btn->setCheckable(true);
        }
        static const QHash<QString, QString> tips = {
            { QStringLiteral("import"), L10n::ui(QStringLiteral("导入书籍（Ctrl+O）")) },
            { QStringLiteral("view_grid"), L10n::ui(QStringLiteral("网格视图（Ctrl+1）")) },
            { QStringLiteral("view_list"), L10n::ui(QStringLiteral("列表视图（Ctrl+2）")) },
            { QStringLiteral("convert_script"), L10n::ui(QStringLiteral("书名简繁转换（Ctrl+T）")) },
            { QStringLiteral("want_read"), L10n::ui(QStringLiteral("添加待读（Alt+W）")) },
        };
        btn->setToolTip(tips.value(id, def.text));
        m_toolButtons.insert(id, btn);
        connect(btn, &QToolButton::clicked, this, [this, id, btn] {
            emit toolTriggered(id, btn->mapToGlobal(QPoint(0, btn->height())));
        });
        m_toolsLayout->addWidget(btn);
    }
}

void TopBar::setToolChecked(const QString &id, bool checked)
{
    if (QToolButton *btn = m_toolButtons.value(id))
        btn->setChecked(checked);
}

QPoint TopBar::toolAnchor(const QString &id) const
{
    if (QToolButton *btn = m_toolButtons.value(id))
        return btn->mapToGlobal(QPoint(0, btn->height()));
    return QPoint();
}

void TopBar::openSearch()
{
    if (!m_searchBtn || !m_searchBtn->isVisible())
        return;
    if (m_searchEdit->width() <= 0) {
        if (m_searchAnim->state() == QAbstractAnimation::Running)
            m_searchAnim->stop();
        m_searchEdit->setVisible(true);
        m_searchAnim->setStartValue(0);
        m_searchAnim->setEndValue(kSearchWidth);
        m_searchAnim->start();
        m_searchEdit->setFocus(Qt::OtherFocusReason);
    } else {
        m_searchEdit->setVisible(true);
        m_searchEdit->setFocus(Qt::OtherFocusReason);
        m_searchEdit->selectAll();
    }
}

void TopBar::toggleSearch()
{
    if (m_searchAnim->state() == QAbstractAnimation::Running)
        return;

    if (m_searchEdit->width() <= 0) {
        // 展开：0 -> kSearchWidth，结束后聚焦方便直接输入
        m_searchEdit->setVisible(true);
        m_searchAnim->stop();
        m_searchAnim->setStartValue(0);
        m_searchAnim->setEndValue(kSearchWidth);
        m_searchAnim->start();
        m_searchEdit->setFocus(Qt::OtherFocusReason);
    } else {
        // 收起：当前宽度 -> 0，结束后隐藏
        m_searchAnim->stop();
        m_searchAnim->setStartValue(m_searchEdit->width());
        m_searchAnim->setEndValue(0);
        m_searchAnim->start();
        if (m_searchEdit->hasFocus())
            setFocus(Qt::OtherFocusReason);
    }
}

void TopBar::setBackdrop(const QImage &backdrop)
{
    m_backdrop = backdrop;
    update();
}

void TopBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 1) 底层：页面内容的模糊快照（没有快照时退回纸白）
    if (!m_backdrop.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(rect(), m_backdrop);
    } else {
        p.fillRect(rect(), Theme::paper());
    }

    // 2) 纸白蒙层：和标题栏同一配方，但稍微更“实”一点，工具按钮文字更清楚
    QColor tint = Theme::glassTint();
    tint.setAlpha(180);
    p.fillRect(rect(), tint);

    // 3) 底部 1px 细线
    p.setPen(Theme::hairline());
    p.drawLine(0, height() - 1, width(), height() - 1);
}
