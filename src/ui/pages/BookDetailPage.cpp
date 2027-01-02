#include "BookDetailPage.h"

#include "../CoverCache.h"
#include "../CoverPlaceholder.h"
#include "../FlowLayout.h"
#include "../Glyphs.h"
#include "../PaperDialog.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"
#include "../../app/AppSettings.h"
#include "../../app/LibraryPaths.h"
#include "../../import/ImportService.h"
#include "../../import/ExportService.h"

#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/CoverDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/OrganizationDao.h"
#include "data/ReadingDao.h"
#include "data/TagCatalog.h"
#include "import/MetadataTools.h"
#include "reading/ComicSeries.h"

#include <QCollator>
#include <QRegularExpression>
#include <QShortcut>
#include <QTextDocument>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include "../L10n.h"
#include <QImage>
#include <functional>
#include <memory>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTimer>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QVector>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QToolButton>
#include <QTimer>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace {

class EpisodeRowFrame : public QFrame
{
public:
    using QFrame::QFrame;
    std::function<void(bool)> hoverChanged;
protected:
    void enterEvent(QEnterEvent *event) override
    {
        QFrame::enterEvent(event);
        if (hoverChanged)
            hoverChanged(true);
    }
    void leaveEvent(QEvent *event) override
    {
        QFrame::leaveEvent(event);
        if (hoverChanged)
            hoverChanged(false);
    }
};

class ClickableEpisodeCard : public QFrame
{
public:
    using QFrame::QFrame;
    std::function<void()> clicked;
protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        QFrame::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && clicked)
            clicked();
    }
};

/** 分集折叠时的渐隐遮罩：底部 / 右侧渐变到卡片底色，提示还有更多分集 */
class EpisodeFadeOverlay : public QWidget
{
public:
    enum Edge { Bottom, Right };
    explicit EpisodeFadeOverlay(Edge edge, QWidget *parent = nullptr)
        : QWidget(parent), m_edge(edge)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_TranslucentBackground, false);
    }
    void setEdge(Edge edge)
    {
        m_edge = edge;
        update();
    }
protected:
    void paintEvent(QPaintEvent *) override
    {
        if (width() <= 0 || height() <= 0)
            return;
        QPainter p(this);
        const QColor bg = Theme::card();
        QLinearGradient g = (m_edge == Bottom)
                ? QLinearGradient(0, 0, 0, height())
                : QLinearGradient(0, 0, width(), 0);
        g.setColorAt(0.0, QColor(bg.red(), bg.green(), bg.blue(), 0));
        g.setColorAt(0.45, QColor(bg.red(), bg.green(), bg.blue(), 150));
        g.setColorAt(0.78, QColor(bg.red(), bg.green(), bg.blue(), 238));
        g.setColorAt(1.0, bg);
        p.fillRect(rect(), g);
    }
private:
    Edge m_edge;
};

/** 承载分集内容 + 渐隐遮罩的容器；遮罩作为子控件浮在内容上方并随尺寸更新 */
class EpisodeFadeHost : public QWidget
{
public:
    explicit EpisodeFadeHost(EpisodeFadeOverlay::Edge edge, QWidget *parent = nullptr)
        : QWidget(parent), m_edge(edge)
    {
        setObjectName(QStringLiteral("EpisodeHost"));
        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(0, 0, 0, 0);
        m_layout->setSpacing(0);
        m_overlay = new EpisodeFadeOverlay(edge, this);
        m_overlay->hide();
    }
    QVBoxLayout *contentLayout() const { return m_layout; }
    void setFadeVisible(bool on)
    {
        m_overlay->setVisible(on);
        if (on) {
            positionOverlay();
            m_overlay->raise();
        }
    }
protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        positionOverlay();
    }
private:
    void positionOverlay()
    {
        if (m_edge == EpisodeFadeOverlay::Bottom) {
            const int fadeH = qMin(height(), 86);
            m_overlay->setGeometry(0, height() - fadeH, width(), fadeH);
        } else {
            const int fadeW = qMin(width(), 104);
            m_overlay->setGeometry(width() - fadeW, 0, fadeW, height());
        }
    }
    EpisodeFadeOverlay::Edge m_edge;
    QVBoxLayout *m_layout = nullptr;
    EpisodeFadeOverlay *m_overlay = nullptr;
};

constexpr int kEpisodeCardColumns = 4;
constexpr int kEpisodeCardGap = 12;
constexpr int kEpisodeCardRowPeek = 64;

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;

QString typeText(BookType type)
{
    return type == BookType::Novel ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"));
}

QString kindText(FileKind kind)
{
    switch (kind) {
    case FileKind::Folder: return L10n::ui(QStringLiteral("文件夹"));
    case FileKind::Zip:    return L10n::ui(QStringLiteral("ZIP 压缩包"));
    case FileKind::Cbz:    return L10n::ui(QStringLiteral("CBZ 漫画包"));
    case FileKind::Txt:    return L10n::ui(QStringLiteral("TXT 文本"));
    case FileKind::Epub:   return L10n::ui(QStringLiteral("EPUB 电子书"));
    default:               return L10n::ui(QStringLiteral("其他"));
    }
}

QString formatSize(qint64 bytes)
{
    if (bytes <= 0)
        return QStringLiteral("—");
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(objectName);
    return label;
}

/** 把任意比例的图片铺满 w×h 并居中裁切（只用于缩略图 / 小封面格，避免留白变形） */
QPixmap scaledCoverPixmap(const QImage &img, int w, int h)
{
    if (img.isNull() || w <= 0 || h <= 0)
        return {};
    const QImage scaled = img.scaled(w, h, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const int x = qMax(0, (scaled.width() - w) / 2);
    const int y = qMax(0, (scaled.height() - h) / 2);
    return QPixmap::fromImage(scaled.copy(x, y, w, h));
}

bool isUnderDir(const QString &path, const QString &dir)
{
    const QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString d = QDir::cleanPath(QFileInfo(dir).absoluteFilePath());
    return !d.isEmpty() && (p == d || p.startsWith(d + QLatin1Char('/')) || p.startsWith(d + QLatin1Char('\\')));
}

void clearLayoutItems(QLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
}

QString promptText(QWidget *parent, const QString &title, const QString &label, bool *okOut = nullptr)
{
    return PaperDialog::getText(parent, title, label, okOut);
}

} // namespace

BookDetailPage::BookDetailPage(Database *database, AppSettings *settings, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
    , m_settings(settings)
{
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 只让视口本身透明；不要写 "background: transparent" 裸规则，否则会级联到页面里所有子控件，
    // 把主按钮 / 标签胶囊等自己 QSS 里的背景色也一起盖成透明
    viewport()->setObjectName(QStringLiteral("PageViewport"));
    viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));

    // 缩略图与预览解码各用一条低并发后台线程，避免同时抢占所有核心拖慢界面
    m_episodeThumbPool.setMaxThreadCount(1);
    m_previewThumbPool.setMaxThreadCount(1);
    m_coverPickTimer = new QTimer(this);
    m_coverPickTimer->setSingleShot(true);
    m_coverPickTimer->setInterval(0);
    connect(m_coverPickTimer, &QTimer::timeout, this, &BookDetailPage::stepCoverPick);

    buildUi();
}

BookDetailPage::~BookDetailPage()
{
    clearPreview();
}

void BookDetailPage::buildUi()
{
    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);

    auto *root = new QVBoxLayout(canvas);
    root->setContentsMargins(34, kContentTop, 34, 44);
    root->setSpacing(16);

    // ---------- 页头 ----------
    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(L10n::ui(QStringLiteral("简介")), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(L10n::ui(QStringLiteral("查看书籍信息，整理简介、标签、评分、阅读状态与收藏夹；简介默认只读，点「编辑」才可修改")),
                                  QStringLiteral("PageSub"), canvas));
    root->addLayout(titleCol);

    // ---------- 文件丢失提示条（默认隐藏；原始文件找不到时显示，位于封面卡片上方保证一打开就能看到） ----------
    m_missingCard = new QFrame(canvas);
    m_missingCard->setObjectName(QStringLiteral("MissingCard"));
    auto *missingLay = new QVBoxLayout(m_missingCard);
    missingLay->setContentsMargins(20, 14, 20, 14);
    missingLay->setSpacing(7);
    auto *missingHead = new QHBoxLayout;
    missingHead->setSpacing(9);
    m_missingBadge = new QLabel(QStringLiteral("!"), m_missingCard);
    m_missingBadge->setObjectName(QStringLiteral("MissingBadge"));
    m_missingBadge->setAlignment(Qt::AlignCenter);
    m_missingBadge->setFixedSize(22, 22);
    m_missingBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    missingHead->addWidget(m_missingBadge, 0, Qt::AlignVCenter);
    m_missingTitle = makeLabel(L10n::ui(QStringLiteral("文件丢失")), QStringLiteral("MissingTitle"), m_missingCard);
    missingHead->addWidget(m_missingTitle, 0, Qt::AlignVCenter);
    missingHead->addStretch(1);
    m_recheckBtn = new QPushButton(L10n::ui(QStringLiteral("重新检测")), m_missingCard);
    m_recheckBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_recheckBtn->setCursor(Qt::PointingHandCursor);
    m_recheckBtn->setFocusPolicy(Qt::NoFocus);
    m_recheckBtn->setFixedHeight(30);
    m_recheckBtn->setToolTip(L10n::ui(QStringLiteral("移动硬盘 / U 盘重新接入后点这里，检查原存储位置并刷新文件记录")));
    connect(m_recheckBtn, &QPushButton::clicked, this, &BookDetailPage::recheckSourceFile);
    missingHead->addWidget(m_recheckBtn);
    m_ignoreMismatchBtn = new QPushButton(L10n::ui(QStringLiteral("忽略标记")), m_missingCard);
    m_ignoreMismatchBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_ignoreMismatchBtn->setCursor(Qt::PointingHandCursor);
    m_ignoreMismatchBtn->setFocusPolicy(Qt::NoFocus);
    m_ignoreMismatchBtn->setFixedHeight(30);
    m_ignoreMismatchBtn->setToolTip(L10n::ui(QStringLiteral("确认这个文件没问题，忽略「元数据不符」提醒（仅页数 / 章节数或重复关联不符时可忽略）")));
    connect(m_ignoreMismatchBtn, &QPushButton::clicked, this, &BookDetailPage::ignoreMismatchedSource);
    missingHead->addWidget(m_ignoreMismatchBtn);
    m_changeSourceBtn = new QPushButton(L10n::ui(QStringLiteral("更改存储位置…")), m_missingCard);
    m_changeSourceBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_changeSourceBtn->setCursor(Qt::PointingHandCursor);
    m_changeSourceBtn->setFocusPolicy(Qt::NoFocus);
    m_changeSourceBtn->setFixedHeight(30);
    m_changeSourceBtn->setToolTip(L10n::ui(QStringLiteral("文件被移动、改名或换了盘符时，选择它现在所在的位置重新关联")));
    connect(m_changeSourceBtn, &QPushButton::clicked, this, &BookDetailPage::changeSourceLocation);
    missingHead->addWidget(m_changeSourceBtn);
    missingLay->addLayout(missingHead);
    m_missingPath = makeLabel(QString(), QStringLiteral("MissingPath"), m_missingCard);
    m_missingPath->setWordWrap(true);
    m_missingPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    missingLay->addWidget(m_missingPath);
    m_missingHint = makeLabel(QString(), QStringLiteral("MissingHint"), m_missingCard);
    m_missingHint->setWordWrap(true);
    missingLay->addWidget(m_missingHint);
    m_missingCard->hide();
    root->addWidget(m_missingCard);

    // ---------- 顶部卡片：封面 + 标题 / 收藏评分 / 操作 ----------
    auto *hero = new QFrame(canvas);
    hero->setObjectName(QStringLiteral("Card"));
    auto *hl = new QHBoxLayout(hero);
    hl->setContentsMargins(26, 24, 26, 24);
    hl->setSpacing(26);

    auto *coverCol = new QVBoxLayout;
    coverCol->setContentsMargins(0, 0, 0, 0);
    coverCol->setSpacing(8);
    auto *coverFrame = new QFrame(hero);
    coverFrame->setObjectName(QStringLiteral("CoverFrame"));
    auto *coverLay = new QVBoxLayout(coverFrame);
    coverLay->setContentsMargins(0, 0, 0, 0);
    coverLay->setSpacing(0);
    m_cover = new CoverPlaceholder(QString(), coverFrame);
    m_cover->setFixedSize(236, 332);
    coverLay->addWidget(m_cover);
    coverCol->addWidget(coverFrame, 0, Qt::AlignHCenter);

    // 更换封面：放在封面卡片外面下方的轻文字链接，不再塞进封面框里显得臃肿
    m_changeCoverBtn = new QPushButton(L10n::ui(QStringLiteral("更换封面…")), hero);
    m_changeCoverBtn->setObjectName(QStringLiteral("TextLinkBtn"));
    m_changeCoverBtn->setFixedHeight(22);
    m_changeCoverBtn->setCursor(Qt::PointingHandCursor);
    m_changeCoverBtn->setFocusPolicy(Qt::NoFocus);
    m_changeCoverBtn->setToolTip(L10n::ui(QStringLiteral("从本地选一张图片作为这本书的自定义封面")));
    connect(m_changeCoverBtn, &QPushButton::clicked, this, &BookDetailPage::changeCover);

    m_manageCoversBtn = new QPushButton(L10n::ui(QStringLiteral("封面管理")), hero);
    m_manageCoversBtn->setObjectName(QStringLiteral("TextLinkBtn"));
    m_manageCoversBtn->setFixedHeight(22);
    m_manageCoversBtn->setCursor(Qt::PointingHandCursor);
    m_manageCoversBtn->setFocusPolicy(Qt::NoFocus);
    m_manageCoversBtn->setToolTip(L10n::ui(QStringLiteral("查看自动提取与手动保存的所有封面，可切换当前封面、删除不要的封面，或从漫画某一页提取封面")));
    connect(m_manageCoversBtn, &QPushButton::clicked, this, &BookDetailPage::toggleCoverPanel);
    auto *coverLinkRow = new QHBoxLayout;
    coverLinkRow->setContentsMargins(0, 0, 0, 0);
    coverLinkRow->setSpacing(14);
    coverLinkRow->addStretch(1);
    coverLinkRow->addWidget(m_changeCoverBtn);
    auto *linkDot = makeLabel(QStringLiteral("·"), QStringLiteral("SectionHint"), hero);
    linkDot->setFixedHeight(22);
    coverLinkRow->addWidget(linkDot);
    coverLinkRow->addWidget(m_manageCoversBtn);
    coverLinkRow->addStretch(1);
    coverCol->addLayout(coverLinkRow);
    coverCol->addStretch(1);
    hl->addLayout(coverCol);

    auto *col = new QVBoxLayout;
    col->setSpacing(10);

    auto *badgeRow = new QHBoxLayout;
    badgeRow->setSpacing(6);
    m_typeBadge = makeLabel(QString(), QStringLiteral("TypeBadgeMuted"), hero);
    m_typeBadge->setAlignment(Qt::AlignCenter);
    m_typeBadge->setFixedHeight(20);
    m_typeBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_kindBadge = makeLabel(QString(), QStringLiteral("TypeBadgeMuted"), hero);
    m_kindBadge->setAlignment(Qt::AlignCenter);
    m_kindBadge->setFixedHeight(20);
    m_kindBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_sourceBadge = makeLabel(L10n::ui(QStringLiteral("本地")), QStringLiteral("TypeBadgeMuted"), hero);
    m_sourceBadge->setAlignment(Qt::AlignCenter);
    m_sourceBadge->setFixedHeight(20);
    m_sourceBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    badgeRow->addWidget(m_typeBadge);
    badgeRow->addWidget(m_kindBadge);
    badgeRow->addWidget(m_sourceBadge);
    badgeRow->addStretch(1);
    col->addLayout(badgeRow);

    m_titleLabel = makeLabel(QString(), QStringLiteral("DetailHeroTitle"), hero);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    col->addWidget(m_titleLabel);

    m_metaLineLabel = makeLabel(QString(), QStringLiteral("DetailMeta"), hero);
    m_metaLineLabel->setWordWrap(true);
    col->addWidget(m_metaLineLabel);

    m_aliasLabel = makeLabel(QString(), QStringLiteral("AliasLine"), hero);
    m_aliasLabel->setWordWrap(true);
    m_aliasLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_aliasLabel->hide();
    col->addWidget(m_aliasLabel);

    col->addSpacing(4);
    auto *starRow = new QHBoxLayout;
    starRow->setSpacing(4);
    starRow->addWidget(makeLabel(L10n::ui(QStringLiteral("评分")), QStringLiteral("FieldLabel"), hero));
    starRow->addSpacing(6);
    for (int i = 0; i < 5; ++i) {
        auto *star = new QToolButton(hero);
        star->setObjectName(QStringLiteral("StarBtn"));
        star->setText(QStringLiteral("★"));
        star->setFixedSize(28, 28);
        star->setCursor(Qt::PointingHandCursor);
        star->setFocusPolicy(Qt::NoFocus);
        star->setToolTip(L10n::ui(QStringLiteral("点击设为 %1 星（再点一次清除）")).arg(i + 1));
        star->installEventFilter(this);
        connect(star, &QToolButton::clicked, this, [this, i] {
            if (!m_book)
                return;
            const int clicked = i + 1;
            // 点当前星级会清除（回到 0 未评分）
            setFavoriteLevel(m_book->favoriteLevel == clicked ? 0 : clicked);
        });
        m_starButtons.append(star);
        starRow->addWidget(star);
    }
    starRow->addSpacing(8);
    m_favoriteState = makeLabel(QString(), QStringLiteral("FavoriteState"), hero);
    m_favoriteState->installEventFilter(this);
    starRow->addWidget(m_favoriteState);
    m_resetRatingBtn = new QPushButton(L10n::ui(QStringLiteral("重置评分")), hero);
    m_resetRatingBtn->setObjectName(QStringLiteral("TextLinkBtn"));
    m_resetRatingBtn->setCursor(Qt::PointingHandCursor);
    m_resetRatingBtn->setFocusPolicy(Qt::NoFocus);
    m_resetRatingBtn->setFixedHeight(24);
    m_resetRatingBtn->setToolTip(L10n::ui(QStringLiteral("把评分清零、回到未评分（误触星标时用）")));
    connect(m_resetRatingBtn, &QPushButton::clicked, this, [this] { setFavoriteLevel(0); });
    starRow->addWidget(m_resetRatingBtn);
    starRow->addStretch(1);
    col->addLayout(starRow);
    col->addSpacing(2);

    // ---------- 标签区（放在标题 / 收藏评分下方、操作按钮上方）：默认只显示这本书已有的标签；点「添加」才展开常用小池 ----------
    auto *tagsCard = new QFrame(hero);
    tagsCard->setObjectName(QStringLiteral("TagSection"));
    auto *tl = new QVBoxLayout(tagsCard);
    tl->setContentsMargins(16, 12, 16, 12);
    tl->setSpacing(6);

    auto *tagsHead = new QHBoxLayout;
    tagsHead->setSpacing(8);
    tagsHead->addWidget(makeLabel(L10n::ui(QStringLiteral("标签")), QStringLiteral("SectionTitle"), tagsCard));
    m_tagCountLabel = makeLabel(L10n::ui(QStringLiteral("已选 0")), QStringLiteral("Pill"), tagsCard);
    m_tagCountLabel->setAlignment(Qt::AlignCenter);
    m_tagCountLabel->setFixedHeight(22);
    m_tagCountLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    tagsHead->addWidget(m_tagCountLabel);
    tagsHead->addStretch(1);
    m_addTagBtn = new QPushButton(L10n::ui(QStringLiteral(" 添加")), tagsCard);
    m_addTagBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_addTagBtn->setIcon(Glyphs::makeIcon(Glyphs::Add, Theme::inkSoft(), 12));
    m_addTagBtn->setIconSize(QSize(13, 13));
    m_addTagBtn->setCursor(Qt::PointingHandCursor);
    m_addTagBtn->setFocusPolicy(Qt::NoFocus);
    m_addTagBtn->setFixedHeight(30);
    m_addTagBtn->setToolTip(L10n::ui(QStringLiteral("从常用标签小池里挑选，也可以添加自定义标签")));
    connect(m_addTagBtn, &QPushButton::clicked, this, &BookDetailPage::toggleAddPanel);
    tagsHead->addWidget(m_addTagBtn);
    tl->addLayout(tagsHead);

    auto *tagsHint = makeLabel(L10n::ui(QStringLiteral("只显示这本书已有的标签；点右上角「添加」从常用小池里挑选，已选标签可直接点 × 移除")),
                               QStringLiteral("SectionHint"), tagsCard);
    tagsHint->setWordWrap(true);
    tl->addWidget(tagsHint);

    m_tagsHost = new QWidget(tagsCard);
    m_tagsHost->setMinimumHeight(26);   // 空状态 / 一行标签高度一致，加第一枚标签时下方不抖动
    m_tagsLayout = new FlowLayout(m_tagsHost, 6, 6);
    m_tagsLayout->setContentsMargins(0, 0, 0, 0);
    tl->addWidget(m_tagsHost);

    // 添加面板：默认隐藏，点右上角「添加」才出现；里面只显示设置页配置的固定标签小池 + 自定义入口
    m_addPanel = new QFrame(tagsCard);
    m_addPanel->setObjectName(QStringLiteral("TagAddPanel"));
    auto *pl = new QVBoxLayout(m_addPanel);
    pl->setContentsMargins(14, 12, 14, 12);
    pl->setSpacing(8);

    auto *poolHead = new QHBoxLayout;
    poolHead->setSpacing(8);
    poolHead->addWidget(makeLabel(L10n::ui(QStringLiteral("常用标签小池")), QStringLiteral("FieldLabel"), m_addPanel));
    m_poolTitleLabel = makeLabel(L10n::ui(QStringLiteral("漫画 · 可在「设置 → 标签」调整")),
                                 QStringLiteral("RowMeta"), m_addPanel);
    poolHead->addWidget(m_poolTitleLabel);
    poolHead->addStretch(1);
    pl->addLayout(poolHead);

    m_poolHost = new QWidget(m_addPanel);
    m_poolLayout = new FlowLayout(m_poolHost, 6, 6);
    m_poolLayout->setContentsMargins(0, 0, 0, 0);
    pl->addWidget(m_poolHost);

    m_customRevealBtn = new QPushButton(L10n::ui(QStringLiteral("＋ 自定义标签…")), m_addPanel);
    m_customRevealBtn->setObjectName(QStringLiteral("CustomTagBtn"));
    m_customRevealBtn->setCursor(Qt::PointingHandCursor);
    m_customRevealBtn->setFocusPolicy(Qt::NoFocus);
    m_customRevealBtn->setFixedHeight(26);
    m_customRevealBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_customRevealBtn->setToolTip(L10n::ui(QStringLiteral("临时给这本书加一个自定义标签，不会进固定小池")));
    connect(m_customRevealBtn, &QPushButton::clicked, this, [this] { setCustomTagRowVisible(true); });
    auto *revealRow = new QHBoxLayout;
    revealRow->setContentsMargins(0, 0, 0, 0);
    revealRow->setSpacing(0);
    revealRow->addWidget(m_customRevealBtn, 0, Qt::AlignLeft);
    revealRow->addStretch(1);
    pl->addLayout(revealRow);

    // 自定义标签输入行：平时隐藏，点「＋ 自定义标签…」才出现
    m_customRow = new QWidget(m_addPanel);
    auto *cr = new QHBoxLayout(m_customRow);
    cr->setContentsMargins(0, 0, 0, 0);
    cr->setSpacing(8);
    m_customEdit = new QLineEdit(m_customRow);
    m_customEdit->setObjectName(QStringLiteral("Field"));
    m_customEdit->setPlaceholderText(L10n::ui(QStringLiteral("输入自定义标签，例如：想重看、朋友推荐…")));
    m_customEdit->setFixedHeight(32);
    m_customAddBtn = new QPushButton(L10n::ui(QStringLiteral("添加")), m_customRow);
    m_customAddBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_customAddBtn->setCursor(Qt::PointingHandCursor);
    m_customAddBtn->setFocusPolicy(Qt::NoFocus);
    m_customAddBtn->setFixedHeight(32);
    m_customCancelBtn = new QPushButton(L10n::ui(QStringLiteral("取消")), m_customRow);
    m_customCancelBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_customCancelBtn->setCursor(Qt::PointingHandCursor);
    m_customCancelBtn->setFocusPolicy(Qt::NoFocus);
    m_customCancelBtn->setFixedHeight(32);
    cr->addWidget(m_customEdit, 1);
    cr->addWidget(m_customAddBtn);
    cr->addWidget(m_customCancelBtn);
    connect(m_customEdit, &QLineEdit::returnPressed, this, &BookDetailPage::addCustomTag);
    connect(m_customAddBtn, &QPushButton::clicked, this, &BookDetailPage::addCustomTag);
    connect(m_customCancelBtn, &QPushButton::clicked, this, [this] { setCustomTagRowVisible(false); });
    m_customRow->hide();
    pl->addWidget(m_customRow);

    m_addPanel->hide();
    tl->addWidget(m_addPanel);
    col->addWidget(tagsCard);

    // ---------- 阅读整理区：阅读状态 + 收藏夹（默认只读态直接点选，不需要先进编辑模式） ----------
    auto *orgCard = new QFrame(hero);
    orgCard->setObjectName(QStringLiteral("TagSection"));
    auto *ol = new QVBoxLayout(orgCard);
    ol->setContentsMargins(16, 12, 16, 12);
    ol->setSpacing(8);

    auto *orgHead = new QHBoxLayout;
    orgHead->setSpacing(8);
    orgHead->addWidget(makeLabel(L10n::ui(QStringLiteral("阅读整理")), QStringLiteral("SectionTitle"), orgCard));
    orgHead->addStretch(1);
    ol->addLayout(orgHead);

    auto *stateRow = new QHBoxLayout;
    stateRow->setSpacing(4);
    auto *stateLabel = makeLabel(L10n::ui(QStringLiteral("阅读状态")), QStringLiteral("FieldLabel"), orgCard);
    stateLabel->setFixedWidth(56);
    stateRow->addWidget(stateLabel);
    const QStringList stateNames = { L10n::ui(QStringLiteral("未读")), L10n::ui(QStringLiteral("在读")), L10n::ui(QStringLiteral("已读完")) };
    for (int i = 0; i < stateNames.size(); ++i) {
        auto *chip = new QPushButton(stateNames.at(i), orgCard);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setFixedHeight(26);
        chip->setToolTip(L10n::ui(QStringLiteral("点击切换整本书的阅读状态")));
        m_stateButtons.append(chip);
        stateRow->addWidget(chip);
        connect(chip, &QPushButton::clicked, this, [this, i] {
            const ShelfQuery::ReadState target = (i == 0) ? ShelfQuery::ReadState::Unread
                                                           : (i == 1 ? ShelfQuery::ReadState::Reading
                                                                     : ShelfQuery::ReadState::Finished);
            applyReadingState(target);
        });
    }
    stateRow->addStretch(1);
    ol->addLayout(stateRow);

    auto *folderRow = new QHBoxLayout;
    folderRow->setSpacing(4);
    auto *folderLabel = makeLabel(L10n::ui(QStringLiteral("收藏夹")), QStringLiteral("FieldLabel"), orgCard);
    folderLabel->setFixedWidth(56);
    folderRow->addWidget(folderLabel, 0, Qt::AlignTop);
    m_folderHost = new QWidget(orgCard);
    m_folderLayout = new FlowLayout(m_folderHost, 6, 6);
    m_folderLayout->setContentsMargins(0, 0, 0, 0);
    folderRow->addWidget(m_folderHost, 1);
    ol->addLayout(folderRow);

    col->addWidget(orgCard);

    col->addStretch(1);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);
    m_readBtn = new QPushButton(L10n::ui(QStringLiteral("开始阅读")), hero);
    m_readBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_readBtn->setCursor(Qt::PointingHandCursor);
    m_readBtn->setFocusPolicy(Qt::NoFocus);
    m_readBtn->setFixedHeight(34);
    connect(m_readBtn, &QPushButton::clicked, this, [this] {
        if (m_bookId > 0)
            emit readRequested(m_bookId);
    });
    m_wantBtn = new QPushButton(L10n::ui(QStringLiteral("加入待读")), hero);
    m_wantBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_wantBtn->setCursor(Qt::PointingHandCursor);
    m_wantBtn->setFocusPolicy(Qt::NoFocus);
    m_wantBtn->setFixedHeight(34);
    connect(m_wantBtn, &QPushButton::clicked, this, &BookDetailPage::toggleReadingList);
    m_revealBtn = new QPushButton(L10n::ui(QStringLiteral("在文件夹中显示")), hero);
    m_revealBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_revealBtn->setCursor(Qt::PointingHandCursor);
    m_revealBtn->setFocusPolicy(Qt::NoFocus);
    m_revealBtn->setFixedHeight(34);
    connect(m_revealBtn, &QPushButton::clicked, this, &BookDetailPage::revealInFolder);
    m_exportBtn = new QPushButton(L10n::ui(QStringLiteral("导出")), hero);
    m_exportBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_exportBtn->setCursor(Qt::PointingHandCursor);
    m_exportBtn->setFocusPolicy(Qt::NoFocus);
    m_exportBtn->setFixedHeight(34);
    m_exportBtn->setToolTip(L10n::ui(QStringLiteral("直接导出原文件 / 默认导出为通用格式")));
    connect(m_exportBtn, &QPushButton::clicked, this, &BookDetailPage::showExportMenu);
    actionRow->addWidget(m_readBtn);
    actionRow->addWidget(m_wantBtn);
    actionRow->addWidget(m_exportBtn);
    actionRow->addWidget(m_revealBtn);
    actionRow->addStretch(1);
    col->addLayout(actionRow);

    hl->addLayout(col, 1);
    root->addWidget(hero);

    // ---------- 分集列表：多集漫画默认直接展示，版式参考漫画详情页的章节列表 ----------
    m_episodePanel = new QFrame(canvas);
    m_episodePanel->setObjectName(QStringLiteral("Card"));
    m_episodePanel->hide();
    auto *epl = new QVBoxLayout(m_episodePanel);
    epl->setContentsMargins(24, 16, 24, 18);
    epl->setSpacing(12);
    auto *epHead = new QHBoxLayout;
    epHead->setSpacing(8);
    auto *epTitleCol = new QVBoxLayout;
    epTitleCol->setContentsMargins(0, 0, 0, 0);
    epTitleCol->setSpacing(2);
    m_episodeSummary = makeLabel(QString(), QStringLiteral("SectionHint"), m_episodePanel);
    epTitleCol->addWidget(m_episodeSummary);
    epHead->addLayout(epTitleCol);
    epHead->addStretch(1);
    // 分集排列方式（无序 / 有序，从合集系统迁入分集）：有序可按上下调整，无序保持原顺序
    {
        const QStringList kindNames = { L10n::ui(QStringLiteral("有序分集")), L10n::ui(QStringLiteral("无序分集")) };
        const QStringList kindTips = { L10n::ui(QStringLiteral("按集号/手动顺序排列，可上移下移")),
                                       L10n::ui(QStringLiteral("默认按文件名排序，同样可以上移下移")) };
        for (int i = 0; i < kindNames.size(); ++i) {
            auto *kb = new QPushButton(kindNames.at(i), m_episodePanel);
            kb->setObjectName(QStringLiteral("EpisodeViewBtn"));
            kb->setCheckable(true);
            kb->setCursor(Qt::PointingHandCursor);
            kb->setFocusPolicy(Qt::NoFocus);
            kb->installEventFilter(this);
            kb->setFixedHeight(26);
            kb->setToolTip(kindTips.at(i));
            m_episodeKindBtns.append(kb);
            epHead->addWidget(kb);
            connect(kb, &QPushButton::clicked, this, [this, i] {
                if (!m_book || !m_database)
                    return;
                const CollectionKind kind = i == 0 ? CollectionKind::Ordered : CollectionKind::Unordered;
                if (m_book->episodeKind == kind)
                    return;
                m_book->episodeKind = kind;
                QString error;
                if (!BookDao(*m_database).update(*m_book, &error)) {
                    emit messageRequested(L10n::ui(QStringLiteral("保存分集排列方式失败：%1")).arg(error));
                    return;
                }
                if (kind == CollectionKind::Unordered && m_files.size() > 1) {
                    // 无序分集默认按文件名自然排序（之后仍可手动上移 / 下移）
                    QList<BookFile> sorted = m_files;
                    QCollator collator;
                    collator.setNumericMode(true);
                    collator.setCaseSensitivity(Qt::CaseInsensitive);
                    auto stemOf = [](const BookFile &f) {
                        const QFileInfo fi(f.path);
                        const QString n = f.kind == FileKind::Folder ? fi.fileName() : fi.completeBaseName();
                        return n.trimmed().isEmpty() ? fi.fileName() : n.trimmed();
                    };
                    std::stable_sort(sorted.begin(), sorted.end(), [&](const BookFile &a, const BookFile &b) {
                        const int cmp = collator.compare(stemOf(a), stemOf(b));
                        if (cmp != 0)
                            return cmp < 0;
                        return collator.compare(a.path, b.path) < 0;
                    });
                    QList<qint64> ids;
                    for (const BookFile &f : sorted)
                        ids.append(f.id);
                    if (!ImportService(*m_database, m_settings ? m_settings->libraryRoot() : QString(), ImportOptions())
                            .reorderEpisodes(m_bookId, ids, &error)) {
                        emit messageRequested(L10n::ui(QStringLiteral("按文件名排序分集失败：%1")).arg(error));
                    } else {
                        m_files = FileDao(*m_database).listByBook(m_bookId);
                    }
                }
                refreshPreview();
                refreshEpisodePanel();
                emit bookChanged(m_bookId);
                emit messageRequested(kind == CollectionKind::Ordered
                                      ? L10n::ui(QStringLiteral("已设为有序分集，可调整集顺序"))
                                      : L10n::ui(QStringLiteral("已设为无序分集，已按文件名排序，仍可手动调整")));
            });
        }
        epHead->addSpacing(4);
    }
    const QStringList viewNames = { L10n::ui(QStringLiteral("紧凑")), L10n::ui(QStringLiteral("卡片")), L10n::ui(QStringLiteral("封面")) };
    const QStringList viewTips = { L10n::ui(QStringLiteral("图一：胶囊式分集列表（默认）")),
                                   L10n::ui(QStringLiteral("图二：带封面缩略图的卡片网格")),
                                   L10n::ui(QStringLiteral("图三：横向封面卡片")) };
    for (int i = 0; i < viewNames.size(); ++i) {
        auto *vb = new QPushButton(viewNames.at(i), m_episodePanel);
        vb->setObjectName(QStringLiteral("EpisodeViewBtn"));
        vb->setCheckable(true);
        vb->setChecked(i == m_episodeViewMode);
        vb->setCursor(Qt::PointingHandCursor);
        vb->setFocusPolicy(Qt::NoFocus);
        vb->installEventFilter(this);
        vb->setFixedHeight(26);
        vb->setToolTip(viewTips.at(i));
        m_episodeViewBtns.append(vb);
        epHead->addWidget(vb);
        connect(vb, &QPushButton::clicked, this, [this, i] {
            m_episodeViewMode = i;
            m_coverDragging = false;
            for (int k = 0; k < m_episodeViewBtns.size(); ++k)
                m_episodeViewBtns.at(k)->setChecked(k == i);
            refreshEpisodePanel();
        });
    }
    epHead->addSpacing(8);
    auto makeLinkBtn = [&](const QString &text, const QString &tip) {
        auto *b = new QPushButton(text, m_episodePanel);
        b->setObjectName(QStringLiteral("TextLinkBtn"));
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedHeight(26);
        b->setToolTip(tip);
        return b;
    };
    auto *importFileBtn = makeLinkBtn(L10n::ui(QStringLiteral("导入文件")), L10n::ui(QStringLiteral("把 CBZ / ZIP 漫画文件添加到分集")));
    connect(importFileBtn, &QPushButton::clicked, this, &BookDetailPage::importEpisodeFile);
    auto *importFolderBtn = makeLinkBtn(L10n::ui(QStringLiteral("导入文件夹")), L10n::ui(QStringLiteral("把漫画文件夹添加到分集")));
    connect(importFolderBtn, &QPushButton::clicked, this, &BookDetailPage::importEpisodeFolder);
    epHead->addWidget(importFileBtn);
    epHead->addWidget(importFolderBtn);
    epl->addLayout(epHead);

    m_episodeRowsHost = new QFrame(m_episodePanel);
    m_episodeRowsHost->setObjectName(QStringLiteral("EpisodeList"));
    m_episodeRowsLayout = new QVBoxLayout(m_episodeRowsHost);
    m_episodeRowsLayout->setContentsMargins(0, 0, 0, 0);
    m_episodeRowsLayout->setSpacing(0);
    epl->addWidget(m_episodeRowsHost);

    root->addWidget(m_episodePanel);
    // ---------- 封面管理面板（默认收起，点「封面管理」展开，不弹原生窗口） ----------
    m_coverPanel = new QFrame(canvas);
    m_coverPanel->setObjectName(QStringLiteral("Card"));
    auto *cpl = new QVBoxLayout(m_coverPanel);
    cpl->setContentsMargins(24, 18, 24, 20);
    cpl->setSpacing(12);
    auto *cpHead = new QHBoxLayout;
    cpHead->setSpacing(10);
    cpHead->addWidget(makeLabel(L10n::ui(QStringLiteral("封面管理")), QStringLiteral("SectionTitle"), m_coverPanel));
    auto *cpHint = makeLabel(L10n::ui(QStringLiteral("自动提取、手动指定与从漫画页面选出的封面都保存在这里，可随时切换或删除")),
                             QStringLiteral("SectionHint"), m_coverPanel);
    cpHint->setWordWrap(true);
    cpHead->addWidget(cpHint, 1);
    cpl->addLayout(cpHead);

    m_coverExtractRow = new QWidget(m_coverPanel);
    auto *exRow = new QHBoxLayout(m_coverExtractRow);
    exRow->setContentsMargins(0, 0, 0, 0);
    exRow->setSpacing(10);
    m_coverPickerBtn = new QPushButton(L10n::ui(QStringLiteral("从漫画页面选封面…")), m_coverExtractRow);
    m_coverPickerBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_coverPickerBtn->setCursor(Qt::PointingHandCursor);
    m_coverPickerBtn->setFocusPolicy(Qt::NoFocus);
    m_coverPickerBtn->setFixedHeight(30);
    m_coverPickerBtn->setToolTip(L10n::ui(QStringLiteral("展开整本漫画的页面缩略图，直接看第几页是哪张图，点哪一页就把那一页设为封面")));
    connect(m_coverPickerBtn, &QPushButton::clicked, this, &BookDetailPage::toggleCoverPagePicker);
    exRow->addWidget(m_coverPickerBtn);
    auto *exHint = makeLabel(L10n::ui(QStringLiteral("展开后能看到每页的缩略图和页码，点某一页即可把它设为当前封面")),
                             QStringLiteral("SectionHint"), m_coverExtractRow);
    exHint->setWordWrap(true);
    exRow->addWidget(exHint, 1);
    cpl->addWidget(m_coverExtractRow);

    m_coverPanelHost = new QWidget(m_coverPanel);
    m_coverPanelHost->setObjectName(QStringLiteral("CoverPanelHost"));
    m_coverPanelLayout = new FlowLayout(m_coverPanelHost, 12, 12);
    m_coverPanelLayout->setContentsMargins(0, 0, 0, 0);
    cpl->addWidget(m_coverPanelHost);

    // 从漫画页面选封面：展开后按页显示缩略图 + 页码（不弹窗口，不靠盲猜页码）
    m_coverPagePicker = new QWidget(m_coverPanel);
    m_coverPagePicker->setObjectName(QStringLiteral("CoverPagePicker"));
    auto *pkLay = new QVBoxLayout(m_coverPagePicker);
    pkLay->setContentsMargins(0, 4, 0, 0);
    pkLay->setSpacing(10);
    pkLay->addWidget(makeLabel(L10n::ui(QStringLiteral("选择页面作为封面（点击图片即提取并设为当前封面，已保存过的页面会标「已保存」）")),
                               QStringLiteral("SectionHint"), m_coverPagePicker));
    m_coverPickHost = new QWidget(m_coverPagePicker);
    m_coverPickHost->setObjectName(QStringLiteral("CoverPickHost"));
    m_coverPickLayout = new FlowLayout(m_coverPickHost, 12, 12);
    m_coverPickLayout->setContentsMargins(0, 0, 0, 0);
    pkLay->addWidget(m_coverPickHost);
    m_coverPagePicker->hide();
    cpl->addWidget(m_coverPagePicker);

    m_coverPanel->hide();
    root->addWidget(m_coverPanel);

    // ---------- 中部两栏：左侧简介（默认只读，点编辑进入修改），右侧文件信息 ----------
    auto *body = new QHBoxLayout;
    body->setSpacing(16);

    auto *introCard = new QFrame(canvas);
    introCard->setObjectName(QStringLiteral("Card"));
    auto *el = new QVBoxLayout(introCard);
    el->setContentsMargins(24, 22, 24, 22);
    el->setSpacing(12);

    auto *introHead = new QHBoxLayout;
    introHead->setSpacing(8);
    introHead->addWidget(makeLabel(L10n::ui(QStringLiteral("简介")), QStringLiteral("SectionTitle"), introCard));
    introHead->addStretch(1);
    m_autofillMetaBtn = new QPushButton(L10n::ui(QStringLiteral("按文件名补全")), introCard);
    m_autofillMetaBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_autofillMetaBtn->setCursor(Qt::PointingHandCursor);
    m_autofillMetaBtn->setFocusPolicy(Qt::NoFocus);
    m_autofillMetaBtn->setFixedHeight(30);
    m_autofillMetaBtn->setToolTip(L10n::ui(QStringLiteral("从原始文件名识别作者 / 出版年份，并清理标题里的作者、年份、[完结]、卷号等噪声；只补空字段，可随时用原始文件名改回")));
    connect(m_autofillMetaBtn, &QPushButton::clicked, this, &BookDetailPage::autofillMetadataFromFilename);
    introHead->addWidget(m_autofillMetaBtn);
    m_editBtn = new QPushButton(L10n::ui(QStringLiteral(" 编辑")), introCard);
    m_editBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_editBtn->setIcon(Glyphs::makeIcon(Glyphs::Edit, Theme::inkSoft(), 12));
    m_editBtn->setIconSize(QSize(13, 13));
    m_editBtn->setCursor(Qt::PointingHandCursor);
    m_editBtn->setFocusPolicy(Qt::NoFocus);
    m_editBtn->setFixedHeight(30);
    m_editBtn->setToolTip(L10n::ui(QStringLiteral("编辑标题、别名、作者与简介（简介支持 Markdown，F5 刷新元数据）")));
    connect(m_editBtn, &QPushButton::clicked, this, &BookDetailPage::enterEditMode);
    introHead->addWidget(m_editBtn);
    el->addLayout(introHead);

    // 只读视图：干净的正文显示，不出现任何输入框
    m_readView = new QWidget(introCard);
    auto *readLay = new QVBoxLayout(m_readView);
    readLay->setContentsMargins(0, 0, 0, 0);
    readLay->setSpacing(0);
    m_descDisplay = makeLabel(QString(), QStringLiteral("DescText"), m_readView);
    m_descDisplay->setTextFormat(Qt::RichText);   // 简介支持 Markdown，渲染成富文本显示
    m_descDisplay->setWordWrap(true);
    m_descDisplay->setOpenExternalLinks(true);
    m_descDisplay->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    m_descDisplay->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_descDisplay->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    readLay->addWidget(m_descDisplay);
    readLay->addStretch(1);

    // 编辑视图：只有点了「编辑」才显示
    m_editView = new QWidget(introCard);
    auto *fl = new QVBoxLayout(m_editView);
    fl->setContentsMargins(0, 0, 0, 0);
    fl->setSpacing(7);
    fl->addWidget(makeLabel(L10n::ui(QStringLiteral("正在编辑：修改后点「保存修改」，点「取消」放弃本次改动")),
                            QStringLiteral("SectionHint"), m_editView));
    fl->addSpacing(2);

    // 原始文件名：补全有误或被部分清理时，可一键填回标题框再手动改完整
    auto *rawRow = new QHBoxLayout;
    rawRow->setSpacing(8);
    m_rawNameHint = makeLabel(QString(), QStringLiteral("SectionHint"), m_editView);
    m_rawNameHint->setWordWrap(true);
    m_rawNameHint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rawRow->addWidget(m_rawNameHint, 1);
    m_useRawNameBtn = new QPushButton(L10n::ui(QStringLiteral("用原始文件名")), m_editView);
    m_useRawNameBtn->setObjectName(QStringLiteral("TextLinkBtn"));
    m_useRawNameBtn->setCursor(Qt::PointingHandCursor);
    m_useRawNameBtn->setFocusPolicy(Qt::NoFocus);
    m_useRawNameBtn->setToolTip(L10n::ui(QStringLiteral("把完整原始文件名填进标题框，可继续手动修改后保存")));
    connect(m_useRawNameBtn, &QPushButton::clicked, this, &BookDetailPage::useRawFilename);
    rawRow->addWidget(m_useRawNameBtn, 0, Qt::AlignVCenter);
    fl->addLayout(rawRow);

    fl->addWidget(makeLabel(L10n::ui(QStringLiteral("标题")), QStringLiteral("FieldLabel"), m_editView));
    m_titleEdit = new QLineEdit(m_editView);
    m_titleEdit->setObjectName(QStringLiteral("Field"));
    m_titleEdit->setPlaceholderText(L10n::ui(QStringLiteral("输入书名")));
    m_titleEdit->setFixedHeight(34);
    fl->addWidget(m_titleEdit);

    fl->addSpacing(2);
    fl->addWidget(makeLabel(L10n::ui(QStringLiteral("别名")), QStringLiteral("FieldLabel"), m_editView));
    m_aliasEdit = new QLineEdit(m_editView);
    m_aliasEdit->setObjectName(QStringLiteral("Field"));
    m_aliasEdit->setPlaceholderText(L10n::ui(QStringLiteral("其他名字 / 外文名，多个用逗号分隔；搜索时可用别名找到这本书")));
    m_aliasEdit->setFixedHeight(34);
    fl->addWidget(m_aliasEdit);

    fl->addSpacing(2);
    fl->addWidget(makeLabel(L10n::ui(QStringLiteral("作者")), QStringLiteral("FieldLabel"), m_editView));
    m_authorEdit = new QLineEdit(m_editView);
    m_authorEdit->setObjectName(QStringLiteral("Field"));
    m_authorEdit->setPlaceholderText(L10n::ui(QStringLiteral("可留空")));
    m_authorEdit->setFixedHeight(34);
    fl->addWidget(m_authorEdit);

    fl->addSpacing(2);
    fl->addWidget(makeLabel(L10n::ui(QStringLiteral("出版时间")), QStringLiteral("FieldLabel"), m_editView));
    m_publishedEdit = new QLineEdit(m_editView);
    m_publishedEdit->setObjectName(QStringLiteral("Field"));
    m_publishedEdit->setPlaceholderText(L10n::ui(QStringLiteral("如 2024-05 或 2024，可留空")));
    m_publishedEdit->setFixedHeight(34);
    fl->addWidget(m_publishedEdit);

    fl->addSpacing(2);
    fl->addWidget(makeLabel(L10n::ui(QStringLiteral("简介")), QStringLiteral("FieldLabel"), m_editView));
    m_descEdit = new QPlainTextEdit(m_editView);
    m_descEdit->setObjectName(QStringLiteral("DescEdit"));
    m_descEdit->setPlaceholderText(L10n::ui(QStringLiteral("写一段介绍吧…")));
    m_descEdit->setMinimumHeight(150);
    m_descEdit->setTabChangesFocus(true);
    fl->addWidget(m_descEdit, 1);

    fl->addSpacing(4);
    auto *editButtons = new QHBoxLayout;
    editButtons->setSpacing(8);
    editButtons->addStretch(1);
    m_cancelEditBtn = new QPushButton(L10n::ui(QStringLiteral("取消")), m_editView);
    m_cancelEditBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_cancelEditBtn->setCursor(Qt::PointingHandCursor);
    m_cancelEditBtn->setFocusPolicy(Qt::NoFocus);
    m_cancelEditBtn->setFixedHeight(32);
    connect(m_cancelEditBtn, &QPushButton::clicked, this, &BookDetailPage::leaveEditMode);
    m_saveBtn = new QPushButton(L10n::ui(QStringLiteral("保存修改")), m_editView);
    m_saveBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_saveBtn->setCursor(Qt::PointingHandCursor);
    m_saveBtn->setFocusPolicy(Qt::NoFocus);
    m_saveBtn->setFixedHeight(32);
    connect(m_saveBtn, &QPushButton::clicked, this, &BookDetailPage::saveChanges);
    editButtons->addWidget(m_cancelEditBtn);
    editButtons->addWidget(m_saveBtn);
    fl->addLayout(editButtons);

    m_editView->hide();
    el->addWidget(m_readView, 1);
    el->addWidget(m_editView, 1);

    body->addWidget(introCard, 3);

    auto *infoCard = new QFrame(canvas);
    infoCard->setObjectName(QStringLiteral("Card"));
    auto *il = new QVBoxLayout(infoCard);
    il->setContentsMargins(24, 22, 24, 22);
    il->setSpacing(12);
    il->addWidget(makeLabel(L10n::ui(QStringLiteral("文件信息")), QStringLiteral("SectionTitle"), infoCard));

    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(9);
    grid->setColumnStretch(1, 1);

    auto addInfoRow = [infoCard, grid](int row, const QString &name, QLabel *value) {
        auto *key = makeLabel(name, QStringLiteral("RowMeta"), infoCard);
        key->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        grid->addWidget(key, row, 0, Qt::AlignTop);
        value->setWordWrap(true);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(value, row, 1);
    };

    m_infoType = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoFormat = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoCount = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoSize = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoAdded = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoRawName = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoPath = makeLabel(QString(), QStringLiteral("PathValue"), infoCard);
    addInfoRow(0, L10n::ui(QStringLiteral("类型")), m_infoType);
    addInfoRow(1, L10n::ui(QStringLiteral("格式")), m_infoFormat);
    addInfoRow(2, L10n::ui(QStringLiteral("页数 / 章节")), m_infoCount);
    addInfoRow(3, L10n::ui(QStringLiteral("大小")), m_infoSize);
    addInfoRow(4, L10n::ui(QStringLiteral("导入时间")), m_infoAdded);
    addInfoRow(5, L10n::ui(QStringLiteral("原始文件名")), m_infoRawName);
    addInfoRow(6, L10n::ui(QStringLiteral("文件路径")), m_infoPath);
    il->addLayout(grid);
    il->addStretch(1);

    body->addWidget(infoCard, 2, Qt::AlignTop);
    root->addLayout(body);

    // ---------- 单本漫画全本缩略图预览（铺满卡片宽度自动换行，随页面向下滚动；点击缩略图直接开始阅读） ----------
    m_previewCard = new QFrame(canvas);
    m_previewCard->setObjectName(QStringLiteral("Card"));
    auto *pv = new QVBoxLayout(m_previewCard);
    pv->setContentsMargins(24, 18, 24, 20);
    pv->setSpacing(14);
    auto *pvHead = new QHBoxLayout;
    pvHead->setSpacing(10);
    pvHead->addWidget(makeLabel(L10n::ui(QStringLiteral("全本预览")), QStringLiteral("SectionTitle"), m_previewCard));
    m_previewSummary = makeLabel(QString(), QStringLiteral("SectionHint"), m_previewCard);
    pvHead->addWidget(m_previewSummary, 1);
    pv->addLayout(pvHead);
    m_previewHost = new QWidget(m_previewCard);
    m_previewHost->setObjectName(QStringLiteral("PreviewHost"));
    m_previewLayout = new FlowLayout(m_previewHost, 12, 12);
    m_previewLayout->setContentsMargins(0, 0, 0, 0);
    pv->addWidget(m_previewHost);
    m_previewMoreBtn = new QPushButton(m_previewCard);
    m_previewMoreBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_previewMoreBtn->setCursor(Qt::PointingHandCursor);
    m_previewMoreBtn->setFocusPolicy(Qt::NoFocus);
    m_previewMoreBtn->setFixedHeight(30);
    m_previewMoreBtn->hide();
    connect(m_previewMoreBtn, &QPushButton::clicked, this, &BookDetailPage::showAllPreviewPages);
    pv->addWidget(m_previewMoreBtn, 0, Qt::AlignHCenter);
    m_previewCard->hide();
    root->addWidget(m_previewCard);

    root->addStretch(1);

    // F5：从书库重新读取本页元数据（简介页内生效，保留滚动位置）
    auto *refreshShortcut = new QShortcut(QKeySequence(Qt::Key_F5), this);
    refreshShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(refreshShortcut, &QShortcut::activated, this, &BookDetailPage::refreshMetadataFromStore);
}

bool BookDetailPage::loadBook(qint64 bookId)
{
    m_bookId = bookId;
    m_hoverStar = 0;
    if (m_customEdit)
        m_customEdit->clear();
    closeAddPanel();
    if (!m_database || !m_database->isOpen()) {
        emit messageRequested(L10n::ui(QStringLiteral("书库数据库未打开")));
        return false;
    }

    QString error;
    const std::optional<Book> book = BookDao(*m_database).findById(bookId, &error);
    if (!book) {
        emit messageRequested(error.isEmpty() ? L10n::ui(QStringLiteral("条目不存在或已被移除"))
                                               : L10n::ui(QStringLiteral("读取简介失败：%1")).arg(error));
        return false;
    }
    m_book = *book;
    m_files = FileDao(*m_database).listByBook(bookId);
    m_coverDragging = false;
    m_aliases = BookDao(*m_database).aliasesFor(bookId);
    m_inReadingList = ReadingDao(*m_database).isInReadingList(bookId);
    // 旧书库首次打开简介页：封面库为空时把 books.cover_path 补进封面库（只补一次，不覆盖已有记录）
    if (m_database && m_database->isOpen())
        CoverDao(*m_database).seedAutoIfEmpty(bookId, m_book->coverPath);

    // 先把编辑框填好，但始终回到只读视图
    {
        const QSignalBlocker b1(m_titleEdit);
        const QSignalBlocker b2(m_authorEdit);
        const QSignalBlocker b3(m_publishedEdit);
        const QSignalBlocker b4(m_descEdit);
        const QSignalBlocker b5(m_aliasEdit);
        m_titleEdit->setText(m_book->title);
        m_authorEdit->setText(m_book->author);
        m_publishedEdit->setText(m_book->publishedOn);
        m_descEdit->setPlainText(m_book->description);
        m_aliasEdit->setText(m_aliases.join(QStringLiteral("，")));
    }
    leaveEditMode();
    refreshHeader();
    refreshReadingListButton();
    refreshTags();
    refreshOrgSection();
    refreshPreview();
    refreshCoverPanel();
    if (m_episodePanel)
        m_episodePanel->hide();
    refreshEpisodePanel();
    verticalScrollBar()->setValue(0);
    return true;
}

void BookDetailPage::refreshOrgSection()
{
    if (!m_folderLayout || !m_database || !m_database->isOpen() || !m_book)
        return;

    // ---- 阅读状态 ----
    ShelfQuery::ReadState state = ShelfQuery::ReadState::Unread;
    const std::optional<ReadingProgress> progress = ReadingDao(*m_database).progressFor(m_bookId);
    if (progress.has_value()) {
        if (progress->finished)
            state = ShelfQuery::ReadState::Finished;
        else if (progress->percent > 0.0)
            state = ShelfQuery::ReadState::Reading;
    }
    const int activeIndex = (state == ShelfQuery::ReadState::Unread) ? 0
                           : (state == ShelfQuery::ReadState::Reading ? 1
                           : (state == ShelfQuery::ReadState::Finished ? 2 : -1));
    for (int i = 0; i < m_stateButtons.size(); ++i)
        m_stateButtons.at(i)->setChecked(i == activeIndex);

    // ---- 收藏夹胶囊 ----
    clearLayoutItems(m_folderLayout);
    OrganizationDao org(*m_database);
    const QList<FavoriteFolder> folders = org.listFavoriteFolders();
    if (folders.isEmpty()) {
        auto *empty = makeLabel(L10n::ui(QStringLiteral("还没有收藏夹")), QStringLiteral("RowMeta"), m_folderHost);
        empty->setFixedHeight(24);
        empty->setAlignment(Qt::AlignVCenter);
        m_folderLayout->addWidget(empty);
    }
    for (const FavoriteFolder &f : folders) {
        const bool inside = org.booksInFavoriteFolder(f.id).contains(m_bookId);
        auto *chip = new QPushButton((inside ? QStringLiteral("✓ ") : QString()) + f.name, m_folderHost);
        chip->setObjectName(QStringLiteral("PoolChip"));
        chip->setCheckable(true);
        chip->setChecked(inside);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setFixedHeight(24);
        chip->setToolTip(inside ? L10n::ui(QStringLiteral("点击从该收藏夹移出")) : L10n::ui(QStringLiteral("点击加入该收藏夹")));
        connect(chip, &QPushButton::clicked, this, [this, id = f.id](bool checked) {
            toggleBookFolder(id, checked);
        });
        m_folderLayout->addWidget(chip);
    }
    auto *newBtn = new QPushButton(L10n::ui(QStringLiteral("＋ 新建收藏夹")), m_folderHost);
    newBtn->setObjectName(QStringLiteral("PoolChip"));
    newBtn->setCursor(Qt::PointingHandCursor);
    newBtn->setFocusPolicy(Qt::NoFocus);
    newBtn->setFixedHeight(24);
    newBtn->setToolTip(L10n::ui(QStringLiteral("新建一个收藏夹并把这本书放进去")));
    connect(newBtn, &QPushButton::clicked, this, &BookDetailPage::createFolderAndAdd);
    m_folderLayout->addWidget(newBtn);
}

void BookDetailPage::applyReadingState(ShelfQuery::ReadState state)
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    ReadingDao reading(*m_database);
    QString error;
    bool ok = true;
    if (state == ShelfQuery::ReadState::Unread) {
        ok = reading.clearProgress(m_bookId, &error);
    } else {
        ReadingProgress prog = reading.progressFor(m_bookId).value_or(ReadingProgress());
        prog.bookId = m_bookId;
        if (state == ShelfQuery::ReadState::Finished) {
            prog.percent = 100.0;
            prog.finished = true;
        } else {
            prog.finished = false;
            if (prog.percent <= 0.0)
                prog.percent = 1.0;
            else if (prog.percent >= 100.0)
                prog.percent = 50.0;
        }
        prog.updatedAt = QDateTime::currentSecsSinceEpoch();
        ok = reading.saveProgress(prog, &error);
    }
    if (!ok) {
        emit messageRequested(L10n::ui(QStringLiteral("更新阅读状态失败：%1")).arg(error));
        return;
    }
    refreshOrgSection();
    emit bookChanged(m_bookId);
}

void BookDetailPage::toggleBookFolder(qint64 folderId, bool inside)
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    OrganizationDao org(*m_database);
    QString error;
    const bool ok = inside ? org.addBookToFavoriteFolder(folderId, m_bookId, &error)
                           : org.removeBookFromFavoriteFolder(folderId, m_bookId, &error);
    if (!ok) {
        emit messageRequested(L10n::ui(QStringLiteral("更新收藏夹失败：%1")).arg(error));
        refreshOrgSection();
        return;
    }
    refreshOrgSection();
    emit bookChanged(m_bookId);
}

void BookDetailPage::createFolderAndAdd()
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    bool ok = false;
    const QString name = promptText(this, L10n::ui(QStringLiteral("新建收藏夹")), L10n::ui(QStringLiteral("收藏夹名称：")), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    OrganizationDao org(*m_database);
    QString error;
    const qint64 id = org.createFavoriteFolder(name.trimmed(), 0, 0, &error);
    if (id <= 0) {
        emit messageRequested(L10n::ui(QStringLiteral("新建收藏夹失败：%1")).arg(error));
        return;
    }
    if (!org.addBookToFavoriteFolder(id, m_bookId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("加入收藏夹失败：%1")).arg(error));
        return;
    }
    emit messageRequested(L10n::ui(QStringLiteral("已新建收藏夹「%1」并加入本书")).arg(name.trimmed()));
    refreshOrgSection();
    emit bookChanged(m_bookId);
}

void BookDetailPage::refreshHeader()
{
    if (!m_book)
        return;
    const Book &book = *m_book;

    m_typeBadge->setText(typeText(book.type));
    m_typeBadge->setObjectName(book.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                            : QStringLiteral("TypeBadgeMuted"));
    m_typeBadge->style()->unpolish(m_typeBadge);
    m_typeBadge->style()->polish(m_typeBadge);

    m_kindBadge->setText(m_files.isEmpty() ? L10n::ui(QStringLiteral("未知格式"))
                                           : kindText(m_files.first().kind));
    m_sourceBadge->setText(L10n::ui(QStringLiteral("来源：本地")));

    m_titleLabel->setText(book.title);
    QStringList meta;
    if (!book.author.isEmpty())
        meta << L10n::ui(QStringLiteral("作者：%1")).arg(book.author);
    if (!book.publishedOn.isEmpty())
        meta << L10n::ui(QStringLiteral("出版：%1")).arg(book.publishedOn);
    if (!book.originalTitle.isEmpty())
        meta << L10n::ui(QStringLiteral("原名：%1")).arg(book.originalTitle);
    m_metaLineLabel->setText(meta.isEmpty() ? L10n::ui(QStringLiteral("暂无作者与出版信息"))
                                            : meta.join(QStringLiteral("  ·  ")));
    if (m_aliasLabel) {
        m_aliasLabel->setText(m_aliases.isEmpty() ? QString()
                                                  : L10n::ui(QStringLiteral("别名：%1")).arg(m_aliases.join(QStringLiteral(" · "))));
        m_aliasLabel->setToolTip(m_aliases.join(QStringLiteral("\n")));
        m_aliasLabel->setVisible(!m_aliases.isEmpty());
    }

    m_cover->setTitle(book.title);
    if (!book.coverPath.isEmpty()) {
        const QPixmap pixmap = CoverCache::load(book.coverPath);
        m_cover->setCoverPixmap(pixmap);
    } else {
        m_cover->setCoverPixmap(QPixmap());
    }

    refreshReadView();
    refreshStars();
    refreshFileInfo();
}

void BookDetailPage::refreshReadView()
{
    if (!m_book || !m_descDisplay)
        return;
    const QString text = m_book->description;
    const bool empty = text.trimmed().isEmpty();
    if (empty) {
        m_descDisplay->setText(L10n::ui(QStringLiteral("还没有简介，点击右上角「编辑」补上一段介绍。")));
    } else {
        // Markdown -> 富文本：支持标题、加粗、斜体、列表、引用、代码、链接；单个换行按 Markdown 规则处理
        QTextDocument doc;
        doc.setDefaultFont(m_descDisplay->font());
        doc.setMarkdown(text, QTextDocument::MarkdownDialectGitHub);
        m_descDisplay->setText(doc.toHtml());
    }
    if (m_descDisplay->property("empty").toBool() != empty) {
        m_descDisplay->setProperty("empty", empty);
        m_descDisplay->style()->unpolish(m_descDisplay);
        m_descDisplay->style()->polish(m_descDisplay);
        m_descDisplay->update();
    }
}

void BookDetailPage::refreshMetadataFromStore()
{
    if (m_bookId <= 0 || !m_database || !m_database->isOpen())
        return;
    const int keepScroll = verticalScrollBar()->value();
    if (!loadBook(m_bookId))
        return;
    verticalScrollBar()->setValue(keepScroll);
    emit messageRequested(L10n::ui(QStringLiteral("已刷新元数据（F5）")));
}

void BookDetailPage::refreshFileInfo()
{
    if (!m_book)
        return;
    refreshMissingBanner();
    const Book &book = *m_book;

    m_infoType->setText(typeText(book.type));

    if (m_files.isEmpty()) {
        m_infoFormat->setText(QStringLiteral("—"));
        m_infoRawName->setText(QStringLiteral("—"));
        m_infoPath->setText(QStringLiteral("—"));
        m_infoPath->setToolTip(QString());
    } else {
        QString fmt = kindText(m_files.first().kind);
        if (m_files.size() > 1)
            fmt += L10n::ui(QStringLiteral("（共 %1 集）")).arg(m_files.size());
        m_infoFormat->setText(fmt);
        const QString rawName = rawFilenameStem();
        m_infoRawName->setText(rawName.isEmpty() ? QStringLiteral("—") : rawName);
        m_infoRawName->setToolTip(rawName);
        const QString native = QDir::toNativeSeparators(m_files.first().path);
        m_infoPath->setText(native);
        m_infoPath->setToolTip(native);
    }
    if (m_autofillMetaBtn)
        m_autofillMetaBtn->setVisible(!rawFilenameStem().isEmpty());

    const QList<Chapter> chapters = m_database ? ChapterDao(*m_database).listByBook(m_bookId)
                                               : QList<Chapter>();
    if (book.type == BookType::Novel) {
        if (chapters.isEmpty()) {
            m_infoCount->setText(QStringLiteral("—"));
        } else {
            qint64 words = 0;
            for (const Chapter &c : chapters)
                words += c.wordCount;
            m_infoCount->setText(L10n::ui(QStringLiteral("%1 章 · %2 字")).arg(chapters.size()).arg(words));
        }
    } else {
        int pages = 0;
        for (const Chapter &c : chapters)
            pages += c.wordCount;
        if (m_files.size() > 1)
            // 多集漫画按集展示，不把各集页数相加成“一本 60 页的漫画”
            m_infoCount->setText(L10n::ui(QStringLiteral("%1 集")).arg(m_files.size()));
        else if (pages <= 0)
            m_infoCount->setText(QStringLiteral("—"));
        else
            m_infoCount->setText(L10n::ui(QStringLiteral("%1 页")).arg(pages));
    }

    qint64 totalSize = 0;
    for (const BookFile &file : m_files)
        totalSize += file.fileSize;
    m_infoSize->setText(formatSize(totalSize));

    if (book.createdAt > 0) {
        m_infoAdded->setText(QDateTime::fromSecsSinceEpoch(book.createdAt)
                                 .toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    } else {
        m_infoAdded->setText(QStringLiteral("—"));
    }
}

bool BookDetailPage::sourceFileAvailable() const
{
    for (const BookFile &file : m_files) {
        if (ImportService::sourceExists(file))
            return true;
    }
    return false;
}

void BookDetailPage::refreshMissingBanner()
{
    if (!m_missingCard)
        return;

    // 同步 book_files.status：路径不存在标 Missing；重新接入后恢复 Ok
    if (m_database && m_database->isOpen() && !m_files.isEmpty()) {
        FileDao fileDao(*m_database);
        for (BookFile &file : m_files) {
            const FileStatus want = ImportService::sourceExists(file) ? FileStatus::Ok : FileStatus::Missing;
            if (file.status != want) {
                QString error;
                if (fileDao.setStatus(file.id, want, &error))
                    file.status = want;
            }
        }
    }

    const int mismatchLevel = m_book ? m_book->sourceMismatch : 0;
    const bool mismatch = mismatchLevel > 0;
    const bool missing = !m_files.isEmpty() && !sourceFileAvailable();
    m_sourceMismatch = mismatch;
    m_sourceMissing = missing;
    m_missingCard->setVisible(mismatch || missing);
    QString state = QString();
    if (missing)
        state = QStringLiteral("missing");           // 文件本身不在（无法阅读）优先展示丢失
    else if (mismatchLevel >= 2)
        state = QStringLiteral("mismatch");
    else if (mismatchLevel == 1)
        state = QStringLiteral("mismatch-meta");
    if (m_missingCard->property("state").toString() != state) {
        m_missingCard->setProperty("state", state);
        m_missingCard->style()->unpolish(m_missingCard);
        m_missingCard->style()->polish(m_missingCard);
        m_missingCard->update();
    }

    if (missing) {
        const BookFile *bad = &m_files.first();
        int missingCount = 0;
        for (const BookFile &file : m_files) {
            if (!ImportService::sourceExists(file)) {
                if (missingCount == 0)
                    bad = &file;
                ++missingCount;
            }
        }
        const QString native = bad->path.trimmed().isEmpty()
                ? L10n::ui(QStringLiteral("（原文件记录没有保存路径）"))
                : QDir::toNativeSeparators(bad->path);
        QString pathLine = L10n::ui(QStringLiteral("丢失前的存储位置：%1")).arg(native);
        if (missingCount > 1)
            pathLine += L10n::ui(QStringLiteral("（共 %1 个文件找不到）")).arg(missingCount);
        m_missingTitle->setText(L10n::ui(QStringLiteral("文件丢失")));
        m_missingPath->setText(pathLine);
        m_missingPath->setToolTip(native);
        m_missingHint->setText(L10n::ui(QStringLiteral(
            "可能是移动硬盘 / U 盘没有接入，或者文件被移动、改名了。重新接入原存储位置后点「重新检测」；"
            "如果文件换了位置，点「更改存储位置…」指向它现在所在的地方。\n"
            "重新关联只更新文件记录，不改书名、简介、封面和书签；如果原位置的文件和元数据对不上，会标记这本书提醒你，但不会拦截阅读。")));
        m_recheckBtn->show();
        m_ignoreMismatchBtn->hide();
        m_changeSourceBtn->setText(L10n::ui(QStringLiteral("更改存储位置…")));
    } else if (mismatch) {
        const QString filePath = m_book->sourceMismatchPath.trimmed().isEmpty()
                ? (m_files.isEmpty() ? QString() : m_files.first().path)
                : m_book->sourceMismatchPath;
        const QString native = filePath.trimmed().isEmpty()
                ? L10n::ui(QStringLiteral("（没有记录文件位置）"))
                : QDir::toNativeSeparators(filePath);
        const QString detail = m_book->sourceMismatchDetail.trimmed().isEmpty()
                ? L10n::ui(QStringLiteral("文件与元数据不一致")) : m_book->sourceMismatchDetail.trimmed();
        m_missingPath->setText(L10n::ui(QStringLiteral("文件位置：%1")).arg(native));
        m_missingPath->setToolTip(native);
        if (mismatchLevel >= 2) {
            m_missingTitle->setText(L10n::ui(QStringLiteral("书名不符 · 已标记（不可忽略）")));
            m_missingHint->setText(L10n::ui(QStringLiteral(
                "%1。\n标记只作提醒，不影响阅读；书名不符属于严重不符，这个标记不能忽略。"
                "如果只是文件名不同，可把文件 / 文件夹改成与书名一致后点「重新检测」，或点「重新选择位置…」改选正确文件。"))
                .arg(detail));
            m_recheckBtn->show();
            m_ignoreMismatchBtn->hide();
            m_changeSourceBtn->setText(L10n::ui(QStringLiteral("重新选择位置…")));
        } else {
            m_missingTitle->setText(L10n::ui(QStringLiteral("元数据不符 · 可忽略")));
            m_missingHint->setText(L10n::ui(QStringLiteral(
                "%1。\n标记只作提醒，不影响阅读；确认这个文件没问题，可以点「忽略标记」去掉，或点「重新选择位置…」改选别的文件。"))
                .arg(detail));
            m_recheckBtn->hide();
            m_ignoreMismatchBtn->show();
            m_ignoreMismatchBtn->setEnabled(true);
            m_changeSourceBtn->setText(L10n::ui(QStringLiteral("重新选择位置…")));
        }
    } else {
        m_ignoreMismatchBtn->hide();
    }

    // 只有文件丢失才禁用阅读 / 打开位置；文件不符标记只提醒，不拦截
    if (m_readBtn) {
        m_readBtn->setEnabled(!missing);
        m_readBtn->setToolTip(missing ? L10n::ui(QStringLiteral("文件丢失，请先重新检测或更改存储位置"))
                                      : (mismatch ? L10n::ui(QStringLiteral("文件已标记与元数据不符，仅作提醒，仍可阅读")) : QString()));
    }
    if (m_revealBtn) {
        m_revealBtn->setEnabled(!missing);
        m_revealBtn->setToolTip(missing ? L10n::ui(QStringLiteral("文件丢失，原存储位置当前无法访问"))
                                        : (mismatch ? L10n::ui(QStringLiteral("文件已标记与元数据不符，仅作提醒，仍可打开文件夹")) : QString()));
    }
}

void BookDetailPage::recheckSourceFile()
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    if (m_files.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("这本书没有文件记录，无法重新检测")));
        return;
    }
    QString root = m_settings ? m_settings->libraryRoot() : QString();
    if (root.isEmpty())
        root = LibraryPaths::defaultRoot();
    ImportService service(*m_database, root, ImportOptions());
    const SourceRelinkResult r = service.refreshBookSource(m_bookId, m_files.first().id);
    if (const std::optional<Book> fresh = BookDao(*m_database).findById(m_bookId))
        m_book = *fresh;
    m_files = FileDao(*m_database).listByBook(m_bookId);
    refreshHeader();
    refreshPreview();
    refreshCoverPanel();
    if (r.ok) {
        emit bookChanged(m_bookId);
        emit messageRequested(r.message);
    } else if (r.mismatch) {
        emit bookChanged(m_bookId);
        emit messageRequested(r.error);
    } else if (r.missing) {
        const QString native = r.path.isEmpty() ? L10n::ui(QStringLiteral("（空）")) : QDir::toNativeSeparators(r.path);
        emit messageRequested(L10n::ui(QStringLiteral("仍未找到文件。丢失前的存储位置：%1。接入移动硬盘 / U 盘后可再点「重新检测」；文件已移动请点「更改存储位置…」")).arg(native));
    } else {
        emit messageRequested(L10n::ui(QStringLiteral("重新检测失败：%1")).arg(r.error));
    }
}

void BookDetailPage::changeSourceLocation()
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    if (m_files.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("这本书没有文件记录，无法更改存储位置")));
        return;
    }
    const BookFile file = m_files.first();
    QString startDir;
    if (m_book && m_book->sourceMismatch && !m_book->sourceMismatchPath.trimmed().isEmpty())
        startDir = QFileInfo(m_book->sourceMismatchPath).absolutePath();
    if (startDir.isEmpty())
        startDir = QFileInfo(file.path).absolutePath();
    if (startDir.isEmpty() || !QDir(startDir).exists())
        startDir = QDir::homePath();

    QString selected;
    const bool reselect = m_book && m_book->sourceMismatch;
    if (file.kind == FileKind::Folder) {
        selected = QFileDialog::getExistingDirectory(
                this, reselect ? L10n::ui(QStringLiteral("重新选择漫画文件夹")) : L10n::ui(QStringLiteral("选择漫画文件夹现在的位置")), startDir);
    } else if (file.kind == FileKind::Txt) {
        selected = QFileDialog::getOpenFileName(
                this, reselect ? L10n::ui(QStringLiteral("重新选择 TXT 小说文件")) : L10n::ui(QStringLiteral("选择 TXT 小说现在的位置")), startDir,
                L10n::ui(QStringLiteral("TXT 文本 (*.txt)")));
    } else if (file.kind == FileKind::Zip || file.kind == FileKind::Cbz) {
        selected = QFileDialog::getOpenFileName(
                this, reselect ? L10n::ui(QStringLiteral("重新选择漫画压缩包")) : L10n::ui(QStringLiteral("选择漫画压缩包现在的位置")), startDir,
                L10n::ui(QStringLiteral("漫画压缩包 (*.zip *.cbz)")));
    } else {
        emit messageRequested(L10n::ui(QStringLiteral("暂不支持重新关联这种文件类型")));
        return;
    }
    if (selected.isEmpty())
        return;

    QString root = m_settings ? m_settings->libraryRoot() : QString();
    if (root.isEmpty())
        root = LibraryPaths::defaultRoot();
    ImportService service(*m_database, root, ImportOptions());
    const SourceRelinkResult r = service.relocateBookSource(m_bookId, file.id, selected);
    if (const std::optional<Book> fresh = BookDao(*m_database).findById(m_bookId))
        m_book = *fresh;
    m_files = FileDao(*m_database).listByBook(m_bookId);
    refreshHeader();
    refreshPreview();
    refreshCoverPanel();
    if (r.ok) {
        emit bookChanged(m_bookId);
        emit messageRequested(r.message);
    } else if (r.mismatch) {
        emit bookChanged(m_bookId);
        emit messageRequested(r.error);
    } else {
        emit messageRequested(L10n::ui(QStringLiteral("无法重新关联：%1")).arg(r.error));
    }
}

void BookDetailPage::ignoreMismatchedSource()
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    QString root = m_settings ? m_settings->libraryRoot() : QString();
    if (root.isEmpty())
        root = LibraryPaths::defaultRoot();
    ImportService service(*m_database, root, ImportOptions());
    const SourceRelinkResult r = service.ignoreMismatchedSource(m_bookId);
    if (const std::optional<Book> fresh = BookDao(*m_database).findById(m_bookId))
        m_book = *fresh;
    m_files = FileDao(*m_database).listByBook(m_bookId);
    refreshHeader();
    if (r.ok) {
        emit bookChanged(m_bookId);
        emit messageRequested(r.message);
    } else {
        emit messageRequested(L10n::ui(QStringLiteral("无法忽略标记：%1")).arg(r.error));
    }
}

void BookDetailPage::refreshStars()
{
    if (!m_book)
        return;
    const int level = qBound(0, m_book->favoriteLevel, 5);
    const int shown = m_hoverStar > 0 ? m_hoverStar : level;
    bool visualChanged = false;
    for (int i = 0; i < m_starButtons.size(); ++i) {
        QToolButton *star = m_starButtons.at(i);
        const bool filled = i < shown;
        if (star->property("filled").toBool() != filled) {
            star->setProperty("filled", filled);
            star->style()->unpolish(star);
            star->style()->polish(star);
            star->update();
            visualChanged = true;
        }
    }
    const QString stateText = level > 0 ? L10n::ui(QStringLiteral("已评分 · %1 星")).arg(level)
                                        : L10n::ui(QStringLiteral("未评分"));
    if (m_favoriteState->text() != stateText) {
        m_favoriteState->setText(stateText);
        visualChanged = true;
    }
    const bool active = level > 0;
    if (m_favoriteState->property("active").toBool() != active) {
        m_favoriteState->setProperty("active", active);
        m_favoriteState->style()->unpolish(m_favoriteState);
        m_favoriteState->style()->polish(m_favoriteState);
        m_favoriteState->update();
        visualChanged = true;
    }
    if (m_resetRatingBtn)
        m_resetRatingBtn->setEnabled(level > 0);
    if (visualChanged)
        scheduleStarRowHeal();
}

void BookDetailPage::scheduleStarRowHeal()
{
    // 分层透明窗口（WA_TranslucentBackground）在非整数缩放（本机 1.14583）下，
    // 子控件局部重绘的脏区右侧可能多清掉 1 个物理像素列，露出桌面形成一条竖线。
    // 星级区 widget 小，直接把整条星级区在父级卡片上重刷一遍，把那条像素用卡片底色补回来。
    if (!m_favoriteState)
        return;
    QWidget *hero = m_favoriteState->parentWidget();
    if (!hero)
        return;
    QTimer::singleShot(0, hero, [this, hero] {
        if (!m_favoriteState || !hero)
            return;
        QRect band = m_favoriteState->geometry();
        for (QToolButton *star : m_starButtons)
            band = band.united(QRect(star->mapTo(hero, QPoint(0, 0)), star->size()));
        hero->update(band.adjusted(-4, -2, 8, 2));
    });
}

bool BookDetailPage::isTagAttached(const QString &name) const
{
    for (const Tag &tag : m_tags) {
        if (tag.name.compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

void BookDetailPage::refreshTags()
{
    clearLayoutItems(m_tagsLayout);

    m_tags = (m_database && m_database->isOpen() && m_bookId > 0)
            ? OrganizationDao(*m_database).tagsForBook(m_bookId)
            : QList<Tag>();

    if (m_tagCountLabel)
        m_tagCountLabel->setText(L10n::ui(QStringLiteral("已选 %1")).arg(m_tags.size()));

    if (m_tags.isEmpty()) {
        m_tagsLayout->addWidget(makeLabel(L10n::ui(QStringLiteral("还没有标签，点击右上角「添加」挑选几个吧")),
                                          QStringLiteral("SectionHint"), m_tagsHost));
    } else {
        for (const Tag &tag : m_tags) {
            auto *chip = new QPushButton(QStringLiteral("# %1   ×").arg(tag.name), m_tagsHost);
            chip->setObjectName(QStringLiteral("TagChip"));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            chip->setToolTip(L10n::ui(QStringLiteral("点击移除标签「%1」")).arg(tag.name));
            const qint64 tagId = tag.id;
            connect(chip, &QPushButton::clicked, this, [this, tagId] { removeTag(tagId); });
            m_tagsLayout->addWidget(chip);
        }
    }
    m_tagsHost->updateGeometry();
    // 添加面板正展开时，同步刷新小池胶囊的选中态
    if (m_addPanel && m_addPanel->isVisible())
        rebuildAddPanel();
}

QStringList BookDetailPage::smallTagPool() const
{
    if (!m_book)
        return {};
    if (m_settings) {
        return m_book->type == BookType::Novel ? m_settings->novelTagPool()
                                               : m_settings->comicTagPool();
    }
    return TagCatalog::defaultSmallPool(m_book->type);
}

void BookDetailPage::rebuildAddPanel()
{
    if (!m_poolLayout || !m_book)
        return;
    clearLayoutItems(m_poolLayout);

    const bool novel = (m_book->type == BookType::Novel);
    m_poolTitleLabel->setText(L10n::ui(QStringLiteral("%1 · 可在「设置 → 标签」调整"))
                                      .arg(novel ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"))));

    const QStringList pool = smallTagPool();
    if (pool.isEmpty()) {
        m_poolLayout->addWidget(makeLabel(
                L10n::ui(QStringLiteral("常用标签小池是空的，请到「设置 → 标签」里从大池挑选；也可以在下面添加自定义标签。")),
                QStringLiteral("SectionHint"), m_poolHost));
    } else {
        for (const QString &tagName : pool) {
            auto *chip = new QPushButton(tagName, m_poolHost);
            chip->setObjectName(QStringLiteral("PoolChip"));
            chip->setCheckable(true);
            const bool attached = isTagAttached(tagName);
            chip->setChecked(attached);
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            chip->setToolTip(attached ? L10n::ui(QStringLiteral("点击移除标签「%1」")).arg(tagName)
                                      : L10n::ui(QStringLiteral("点击添加标签「%1」")).arg(tagName));
            connect(chip, &QPushButton::clicked, this, [this, tagName] { togglePoolTag(tagName); });
            m_poolLayout->addWidget(chip);
        }
    }
    m_poolHost->updateGeometry();
    m_addPanel->updateGeometry();
    if (widget())
        widget()->updateGeometry();
}

void BookDetailPage::toggleAddPanel()
{
    if (m_addPanel && m_addPanel->isVisible())
        closeAddPanel();
    else
        openAddPanel();
}

void BookDetailPage::openAddPanel()
{
    if (!m_book || !m_addPanel)
        return;
    setCustomTagRowVisible(false);
    rebuildAddPanel();
    m_addPanel->show();
    m_addTagBtn->setText(L10n::ui(QStringLiteral("收起")));
    m_addTagBtn->setIcon(QIcon());
    m_addTagBtn->setToolTip(L10n::ui(QStringLiteral("收起常用标签小池")));
    if (widget())
        widget()->updateGeometry();
}

void BookDetailPage::closeAddPanel()
{
    if (m_addPanel && m_addPanel->isVisible())
        m_addPanel->hide();
    if (m_addTagBtn) {
        m_addTagBtn->setText(L10n::ui(QStringLiteral(" 添加")));
        m_addTagBtn->setIcon(Glyphs::makeIcon(Glyphs::Add, Theme::inkSoft(), 12));
        m_addTagBtn->setToolTip(L10n::ui(QStringLiteral("从常用标签小池里挑选，也可以添加自定义标签")));
    }
    setCustomTagRowVisible(false);
}

void BookDetailPage::setCustomTagRowVisible(bool visible)
{
    if (!m_customRow || !m_customRevealBtn)
        return;
    m_customRow->setVisible(visible);
    m_customRevealBtn->setVisible(!visible);
    if (visible) {
        m_customEdit->setFocus(Qt::OtherFocusReason);
    } else if (m_customEdit) {
        m_customEdit->clear();
    }
}

void BookDetailPage::enterEditMode()
{
    if (!m_book)
        return;
    {
        const QSignalBlocker b1(m_titleEdit);
        const QSignalBlocker b2(m_authorEdit);
        const QSignalBlocker b3(m_publishedEdit);
        const QSignalBlocker b4(m_descEdit);
        m_titleEdit->setText(m_book->title);
        m_authorEdit->setText(m_book->author);
        m_publishedEdit->setText(m_book->publishedOn);
        m_descEdit->setPlainText(m_book->description);
    }
    m_readView->hide();
    m_editBtn->hide();
    const QString raw = rawFilenameStem();
    if (m_rawNameHint)
        m_rawNameHint->setText(raw.isEmpty() ? L10n::ui(QStringLiteral("没有可用的原始文件名"))
                                             : L10n::ui(QStringLiteral("原始文件名：%1")).arg(raw));
    if (m_useRawNameBtn)
        m_useRawNameBtn->setVisible(!raw.isEmpty());
    m_editView->show();
    m_titleEdit->setFocus(Qt::OtherFocusReason);
    m_titleEdit->selectAll();
}

QString BookDetailPage::rawFilenameStem() const
{
    if (m_files.isEmpty())
        return QString();
    const BookFile &file = m_files.first();
    return MetadataTools::rawStemFromPath(file.path, file.kind == FileKind::Folder);
}

void BookDetailPage::useRawFilename()
{
    const QString raw = rawFilenameStem();
    if (raw.isEmpty() || !m_titleEdit)
        return;
    m_titleEdit->setText(raw);
    m_titleEdit->setFocus(Qt::OtherFocusReason);
    m_titleEdit->setCursorPosition(raw.size());
}

void BookDetailPage::autofillMetadataFromFilename()
{
    if (!m_book || m_bookId <= 0 || !m_database || !m_database->isOpen())
        return;
    const QString raw = rawFilenameStem();
    if (raw.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("没有可用的原始文件名，无法补全")));
        return;
    }
    const MetadataTools::FilenameInfo parsed = MetadataTools::parseFilenameStem(raw);
    Book updated = *m_book;
    bool changed = false;
    // 只补空字段，不覆盖用户已经填过的作者 / 出版时间
    if (!parsed.author.isEmpty() && updated.author.trimmed().isEmpty()) {
        updated.author = parsed.author;
        changed = true;
    }
    if (!parsed.publishedOn.isEmpty() && updated.publishedOn.trimmed().isEmpty()) {
        updated.publishedOn = parsed.publishedOn;
        changed = true;
    }
    // 标题仍是原始文件名（或已是解析后的标题）时才采用解析结果；用户改过的标题不动
    const QString curTitle = updated.title.trimmed();
    if (!parsed.title.isEmpty() && parsed.title != raw && curTitle == raw) {
        updated.title = parsed.title;
        changed = true;
    }
    if (!changed) {
        emit messageRequested(L10n::ui(QStringLiteral("没有可补全的字段（已填内容不会覆盖）")));
        return;
    }
    QString error;
    if (!BookDao(*m_database).update(updated, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("补全失败：%1")).arg(error));
        return;
    }
    *m_book = updated;
    refreshHeader();
    emit bookChanged(m_bookId);
    emit messageRequested(L10n::ui(QStringLiteral("已按文件名补全元数据（可用「编辑 → 用原始文件名」改回）")));
}

bool BookDetailPage::handleEscapeKey()
{
    if (m_editView && m_editView->isVisible()) {
        leaveEditMode();
        return true;
    }
    return false;
}

void BookDetailPage::leaveEditMode()
{
    if (m_editView)
        m_editView->hide();
    if (m_readView)
        m_readView->show();
    if (m_editBtn)
        m_editBtn->show();
}

void BookDetailPage::saveChanges()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const QString title = m_titleEdit->text().trimmed();
    if (title.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("标题不能为空")));
        m_titleEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    const QString author = m_authorEdit->text().trimmed();
    const QString publishedOn = m_publishedEdit->text().trimmed();
    const QString description = m_descEdit->toPlainText();

    // 别名：逗号 / 分号 / 顿号 / 换行分隔，去空去重（不区分大小写）
    QStringList newAliases;
    const QString aliasRaw = m_aliasEdit->text();
    const QStringList parts = aliasRaw.split(QRegularExpression(QStringLiteral("[，,;；、\\n]+")), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString alias = part.trimmed();
        if (alias.isEmpty())
            continue;
        bool duplicate = false;
        for (const QString &existing : newAliases) {
            if (existing.compare(alias, Qt::CaseInsensitive) == 0) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate)
            newAliases << alias;
    }
    const bool aliasesChanged = newAliases != m_aliases;

    Book updated = *m_book;
    updated.title = title;
    updated.author = author;
    updated.publishedOn = publishedOn;
    updated.description = description;

    // 没有改动就直接退出编辑态，不白写一次 updated_at
    if (updated.title == m_book->title
            && updated.author == m_book->author
            && updated.publishedOn == m_book->publishedOn
            && updated.description == m_book->description
            && !aliasesChanged) {
        leaveEditMode();
        return;
    }

    QString error;
    if (!BookDao(*m_database).update(updated, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("保存失败：%1")).arg(error));
        return;
    }
    if (aliasesChanged && !BookDao(*m_database).setAliases(m_bookId, newAliases, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("保存别名失败：%1")).arg(error));
        return;
    }
    if (aliasesChanged)
        m_aliases = newAliases;
    *m_book = updated;
    leaveEditMode();
    refreshHeader();
    emit bookChanged(m_bookId);
    emit messageRequested(L10n::ui(QStringLiteral("已保存修改")));
}

void BookDetailPage::changeCover()
{
    if (!m_book || m_bookId <= 0 || !m_database || !m_database->isOpen())
        return;
    const QString file = QFileDialog::getOpenFileName(
        this, L10n::ui(QStringLiteral("选择自定义封面")), QString(),
        L10n::ui(QStringLiteral("图片文件 (*.jpg *.jpeg *.png *.webp *.bmp)")));
    if (file.isEmpty())
        return;
    QImage img(file);
    if (img.isNull()) {
        emit messageRequested(L10n::ui(QStringLiteral("无法读取这张图片（格式不支持或文件已损坏）")));
        return;
    }
    addCoverFromImage(img, QStringLiteral("custom"), QStringLiteral("manual"), 0,
                      L10n::ui(QStringLiteral("已保存为当前封面")));
}

bool BookDetailPage::addCoverFromImage(const QImage &sourceImg, const QString &prefix,
                                       const QString &source, int pageIndex,
                                       const QString &successMessage)
{
    if (!m_book || m_bookId <= 0 || !m_database || !m_database->isOpen())
        return false;
    QImage img = sourceImg;
    if (img.isNull()) {
        emit messageRequested(L10n::ui(QStringLiteral("这张图片无法读取或已损坏")));
        return false;
    }
    if (img.width() > 640)
        img = img.scaledToWidth(640, Qt::SmoothTransformation);

    QString root = m_settings ? m_settings->libraryRoot() : QString();
    if (root.isEmpty())
        root = LibraryPaths::defaultRoot();
    const QString dir = LibraryPaths::coversDir(root);
    if (!QDir().mkpath(dir)) {
        emit messageRequested(L10n::ui(QStringLiteral("无法创建封面目录：%1")).arg(QDir::toNativeSeparators(dir)));
        return false;
    }
    // 每次保存都用唯一文件名，不覆盖旧封面（多封面管理可以随时切回）
    QString dest;
    qint64 stamp = QDateTime::currentMSecsSinceEpoch();
    do {
        dest = dir + QLatin1Char('/')
                + QStringLiteral("%1_%2_%3.jpg").arg(prefix).arg(m_bookId).arg(stamp++);
    } while (QFileInfo::exists(dest));
    if (!img.save(dest, "JPG", 90)) {
        emit messageRequested(L10n::ui(QStringLiteral("保存封面失败，请检查书库目录是否可写")));
        return false;
    }

    QString error;
    CoverDao covers(*m_database);
    const qint64 coverId = covers.add(m_bookId, dest, source, pageIndex, &error);
    if (coverId <= 0) {
        QFile::remove(dest);
        emit messageRequested(L10n::ui(QStringLiteral("保存封面记录失败：%1")).arg(error));
        return false;
    }
    if (!covers.setActive(m_bookId, coverId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("切换封面失败：%1")).arg(error));
        return false;
    }
    m_book->coverPath = dest;
    refreshHeader();
    refreshCoverPanel();
    emit bookChanged(m_bookId);
    emit messageRequested(successMessage);
    return true;
}

void BookDetailPage::toggleCoverPanel()
{
    if (!m_coverPanel)
        return;
    // 面板内容已在 loadBook / 封面变化时维护好，这里只切换可见性，不重建、不闪烁
    m_coverPanel->setVisible(!m_coverPanel->isVisible());
}

void BookDetailPage::refreshCoverPanel()
{
    if (!m_coverPanel || !m_coverPanelLayout || !m_database || !m_database->isOpen() || m_bookId <= 0)
        return;

    // 整块重排时关闭重绘，避免旧卡片先隐藏、新卡片再出现造成闪一下
    m_coverPanel->setUpdatesEnabled(false);

    m_covers = CoverDao(*m_database).listByBook(m_bookId);
    if (m_manageCoversBtn)
        m_manageCoversBtn->setText(L10n::ui(QStringLiteral("封面管理（%1）")).arg(m_covers.size()));

    const bool canExtract = m_book && m_book->type == BookType::Comic && m_previewTotal > 0
            && m_previewDoc != nullptr;
    if (m_coverExtractRow)
        m_coverExtractRow->setVisible(canExtract);
    if (!canExtract) {
        if (m_coverPickTimer)
            m_coverPickTimer->stop();
        m_coverPickerExpanded = false;
        if (m_coverPickLayout)
            clearLayoutItems(m_coverPickLayout);
        if (m_coverPagePicker)
            m_coverPagePicker->hide();
    }
    if (m_coverPickerBtn) {
        m_coverPickerBtn->setText(m_coverPickerExpanded ? L10n::ui(QStringLiteral("收起页面选择"))
                                                        : L10n::ui(QStringLiteral("从漫画页面选封面…")));
    }

    clearLayoutItems(m_coverPanelLayout);
    if (m_covers.isEmpty()) {
        auto *empty = makeLabel(L10n::ui(QStringLiteral("还没有封面，点封面上方的「更换封面…」，漫画也可以从页面提取")),
                                QStringLiteral("SectionHint"), m_coverPanelHost);
        empty->setWordWrap(true);
        m_coverPanelLayout->addWidget(empty);
    } else {
        for (const BookCover &cover : m_covers) {
            const bool active = m_book && !m_book->coverPath.isEmpty()
                    && QDir::cleanPath(cover.path).compare(QDir::cleanPath(m_book->coverPath),
                                                           Qt::CaseInsensitive) == 0;
            auto *tile = new QFrame(m_coverPanelHost);
            tile->setObjectName(QStringLiteral("CoverTile"));
            tile->setProperty("active", active);
            tile->setFixedWidth(150);
            auto *tl = new QVBoxLayout(tile);
            tl->setContentsMargins(10, 10, 10, 10);
            tl->setSpacing(6);

            auto *thumb = new QLabel(tile);
            thumb->setObjectName(QStringLiteral("CoverTileThumb"));
            thumb->setFixedSize(130, 180);
            thumb->setAlignment(Qt::AlignCenter);
            const QPixmap pm = scaledCoverPixmap(QImage(cover.path), 130, 180);
            if (pm.isNull())
                thumb->setText(L10n::ui(QStringLiteral("封面文件丢失")));
            else
                thumb->setPixmap(pm);
            tl->addWidget(thumb, 0, Qt::AlignHCenter);

            QString srcText;
            if (cover.source == QStringLiteral("auto")) {
                srcText = cover.pageIndex > 0 ? L10n::ui(QStringLiteral("自动提取 · 第 %1 页")).arg(cover.pageIndex)
                                              : L10n::ui(QStringLiteral("自动提取"));
            } else if (cover.source == QStringLiteral("page")) {
                srcText = L10n::ui(QStringLiteral("提取自第 %1 页")).arg(qMax(1, cover.pageIndex));
            } else {
                srcText = L10n::ui(QStringLiteral("手动指定"));
            }
            auto *meta = makeLabel(srcText, QStringLiteral("CoverTileMeta"), tile);
            meta->setAlignment(Qt::AlignHCenter);
            tl->addWidget(meta);

            if (active) {
                auto *badge = makeLabel(L10n::ui(QStringLiteral("当前封面")), QStringLiteral("CoverActiveBadge"), tile);
                badge->setAlignment(Qt::AlignCenter);
                badge->setFixedHeight(26);
                tl->addWidget(badge);
            } else {
                auto *btns = new QHBoxLayout;
                btns->setContentsMargins(0, 0, 0, 0);
                btns->setSpacing(4);
                auto *useBtn = new QPushButton(L10n::ui(QStringLiteral("设为封面")), tile);
                useBtn->setObjectName(QStringLiteral("CoverTileBtn"));
                useBtn->setCursor(Qt::PointingHandCursor);
                useBtn->setFocusPolicy(Qt::NoFocus);
                useBtn->setFixedHeight(26);
                connect(useBtn, &QPushButton::clicked, this, [this, id = cover.id] { setActiveCover(id); });
                auto *delBtn = new QPushButton(L10n::ui(QStringLiteral("删除")), tile);
                delBtn->setObjectName(QStringLiteral("CoverTileBtn"));
                delBtn->setCursor(Qt::PointingHandCursor);
                delBtn->setFocusPolicy(Qt::NoFocus);
                delBtn->setFixedHeight(26);
                connect(delBtn, &QPushButton::clicked, this, [this, id = cover.id] { removeCover(id); });
                btns->addWidget(useBtn, 1);
                btns->addWidget(delBtn);
                tl->addLayout(btns);
            }
            m_coverPanelLayout->addWidget(tile);
        }
    }
    m_coverPanelHost->updateGeometry();

    if (canExtract && m_coverPickerExpanded) {
        buildCoverPagePicker();
    } else {
        if (m_coverPickTimer)
            m_coverPickTimer->stop();
        if (m_coverPickLayout)
            clearLayoutItems(m_coverPickLayout);
        if (m_coverPagePicker)
            m_coverPagePicker->hide();
        m_coverPickNext = 0;
        m_coverPickTotal = 0;
    }

    m_coverPanel->setUpdatesEnabled(true);
    m_coverPanel->update();
}

void BookDetailPage::toggleCoverPagePicker()
{
    if (!m_previewDoc || m_previewTotal <= 0 || !m_coverPagePicker) {
        emit messageRequested(L10n::ui(QStringLiteral("当前没有可读取的漫画页面")));
        return;
    }
    m_coverPickerExpanded = !m_coverPickerExpanded;
    if (m_coverPickerExpanded) {
        m_coverPagePicker->show();
        if (m_coverPickerBtn)
            m_coverPickerBtn->setText(L10n::ui(QStringLiteral("收起页面选择")));
        buildCoverPagePicker();
    } else {
        if (m_coverPickTimer)
            m_coverPickTimer->stop();
        if (m_coverPickLayout)
            clearLayoutItems(m_coverPickLayout);
        m_coverPagePicker->hide();
        m_coverPickNext = 0;
        if (m_coverPickerBtn)
            m_coverPickerBtn->setText(L10n::ui(QStringLiteral("从漫画页面选封面…")));
    }
}

void BookDetailPage::clearCoverPicker()
{
    if (m_coverPickTimer)
        m_coverPickTimer->stop();
    if (m_coverPickLayout)
        clearLayoutItems(m_coverPickLayout);
    if (m_coverPagePicker)
        m_coverPagePicker->hide();
    m_coverPickerExpanded = false;
    m_coverPickNext = 0;
    m_coverPickTotal = 0;
    if (m_coverPickerBtn)
        m_coverPickerBtn->setText(L10n::ui(QStringLiteral("从漫画页面选封面…")));
}

void BookDetailPage::buildCoverPagePicker()
{
    if (!m_coverPickLayout || !m_coverPickHost)
        return;
    if (m_coverPickTimer)
        m_coverPickTimer->stop();
    clearLayoutItems(m_coverPickLayout);
    m_coverPickNext = 0;
    m_coverPickTotal = m_previewDoc ? m_previewDoc->pageCount() : 0;
    if (m_coverPickTotal <= 0) {
        m_coverPagePicker->hide();
        m_coverPickerExpanded = false;
        return;
    }
    stepCoverPick();
    if (m_coverPickNext < m_coverPickTotal)
        m_coverPickTimer->start();
}

void BookDetailPage::stepCoverPick()
{
    if (!m_previewDoc || !m_coverPickLayout || !m_coverPickHost || m_coverPickNext >= m_coverPickTotal) {
        if (m_coverPickTimer)
            m_coverPickTimer->stop();
        return;
    }
    const int page = m_coverPickNext + 1;
    ++m_coverPickNext;
    QString error;
    const QImage img = m_previewDoc->image(page - 1, &error);

    bool saved = false;
    for (const BookCover &cover : m_covers) {
        if (cover.source == QStringLiteral("page") && cover.pageIndex == page) {
            saved = true;
            break;
        }
    }

    auto *tile = new QFrame(m_coverPickHost);
    tile->setObjectName(QStringLiteral("CoverPickTile"));
    tile->setProperty("coverPickPage", page);
    tile->setProperty("saved", saved);
    tile->setAttribute(Qt::WA_Hover, true);
    tile->setCursor(Qt::PointingHandCursor);
    tile->setToolTip(saved ? L10n::ui(QStringLiteral("第 %1 页 · 已有该页封面，点击切换为当前封面")).arg(page)
                           : L10n::ui(QStringLiteral("第 %1 页 · 点击提取并设为当前封面")).arg(page));
    tile->installEventFilter(this);
    auto *tl = new QVBoxLayout(tile);
    tl->setContentsMargins(5, 5, 5, 5);
    tl->setSpacing(4);

    auto *thumb = new QLabel(tile);
    thumb->setObjectName(QStringLiteral("CoverPickThumb"));
    thumb->setFixedSize(116, 154);
    thumb->setAlignment(Qt::AlignCenter);
    thumb->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    const QPixmap pm = scaledCoverPixmap(img, 116, 154);
    if (pm.isNull())
        thumb->setText(L10n::ui(QStringLiteral("无法读取")));
    else
        thumb->setPixmap(pm);
    tl->addWidget(thumb);

    auto *pageLabel = makeLabel(saved ? L10n::ui(QStringLiteral("第 %1 页 · 已保存")).arg(page)
                                      : L10n::ui(QStringLiteral("第 %1 页")).arg(page),
                                QStringLiteral("CoverPickPage"), tile);
    pageLabel->setAlignment(Qt::AlignCenter);
    pageLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    tl->addWidget(pageLabel);

    m_coverPickLayout->addWidget(tile);
    m_coverPickHost->updateGeometry();
    if (m_coverPickNext < m_coverPickTotal)
        m_coverPickTimer->start();
}

void BookDetailPage::pickCoverFromPage(int page)
{
    if (page <= 0)
        return;
    for (const BookCover &cover : m_covers) {
        if (cover.source == QStringLiteral("page") && cover.pageIndex == page) {
            // 已保存过的页面：直接切换为当前封面，并收起选择器看结果
            m_coverPickerExpanded = false;
            setActiveCover(cover.id);
            return;
        }
    }
    extractCoverFromPage(page);
}

void BookDetailPage::extractCoverFromPage(int page)
{
    if (!m_book || m_book->type != BookType::Comic || page <= 0)
        return;
    QString error;
    QImage img;
    if (m_previewDoc && page <= m_previewDoc->pageCount()) {
        img = m_previewDoc->image(page - 1, &error);
    } else {
        const BookFile *readable = nullptr;
        for (const BookFile &file : m_files) {
            if (ImportService::sourceExists(file)) {
                readable = &file;
                break;
            }
        }
        if (!readable) {
            emit messageRequested(L10n::ui(QStringLiteral("原始文件不在，无法从漫画页面提取封面")));
            return;
        }
        ComicDocument doc;
        const QString zipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
        if (!doc.open(*readable, zipEncoding, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("无法打开漫画：%1")).arg(error));
            return;
        }
        if (page > doc.pageCount()) {
            emit messageRequested(L10n::ui(QStringLiteral("页号超出范围（共 %1 页）")).arg(doc.pageCount()));
            return;
        }
        img = doc.image(page - 1, &error);
    }
    if (img.isNull()) {
        emit messageRequested(L10n::ui(QStringLiteral("读取第 %1 页失败：%2")).arg(page).arg(error));
        return;
    }
    // 提取成功后自动收起页面选择，直接看到新封面进入封面列表
    const bool wasExpanded = m_coverPickerExpanded;
    m_coverPickerExpanded = false;
    if (!addCoverFromImage(img, QStringLiteral("page"), QStringLiteral("page"), page,
                           L10n::ui(QStringLiteral("已从第 %1 页提取封面并设为当前封面")).arg(page))) {
        m_coverPickerExpanded = wasExpanded;
        if (m_coverPickerBtn) {
            m_coverPickerBtn->setText(m_coverPickerExpanded ? L10n::ui(QStringLiteral("收起页面选择"))
                                                            : L10n::ui(QStringLiteral("从漫画页面选封面…")));
        }
    }
}

void BookDetailPage::setActiveCover(qint64 coverId)
{
    if (!m_book || m_bookId <= 0 || !m_database || !m_database->isOpen())
        return;
    QString path;
    for (const BookCover &c : m_covers) {
        if (c.id == coverId) {
            path = c.path;
            break;
        }
    }
    if (path.isEmpty()) {
        refreshCoverPanel();
        return;
    }
    QString error;
    if (!CoverDao(*m_database).setActive(m_bookId, coverId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("切换封面失败：%1")).arg(error));
        return;
    }
    m_book->coverPath = path;
    refreshHeader();
    refreshCoverPanel();
    emit bookChanged(m_bookId);
    emit messageRequested(L10n::ui(QStringLiteral("已切换当前封面")));
}

void BookDetailPage::removeCover(qint64 coverId)
{
    if (!m_book || m_bookId <= 0 || !m_database || !m_database->isOpen())
        return;
    const BookCover *target = nullptr;
    for (const BookCover &c : m_covers) {
        if (c.id == coverId) {
            target = &c;
            break;
        }
    }
    if (!target) {
        refreshCoverPanel();
        return;
    }
    if (!m_book->coverPath.isEmpty()
            && QDir::cleanPath(target->path).compare(QDir::cleanPath(m_book->coverPath),
                                                     Qt::CaseInsensitive) == 0) {
        emit messageRequested(L10n::ui(QStringLiteral("当前封面不能删除，先把其他封面设为当前封面")));
        return;
    }
    QString root = m_settings ? m_settings->libraryRoot() : QString();
    if (root.isEmpty())
        root = LibraryPaths::defaultRoot();
    const QString coversDir = LibraryPaths::coversDir(root);
    const QString path = target->path;
    QString error;
    if (!CoverDao(*m_database).remove(coverId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("删除封面失败：%1")).arg(error));
        return;
    }
    if (isUnderDir(path, coversDir))
        QFile::remove(path);
    refreshCoverPanel();
    emit messageRequested(L10n::ui(QStringLiteral("已删除封面")));
}

// ---------------- 全本缩略图预览 ----------------

static constexpr int kPreviewInitialPages = 5;
static constexpr int kPreviewBatchSize = 5;

void BookDetailPage::clearPreview()
{
    clearCoverPicker();
    ++m_previewGeneration;   // 让尚未结束的后台缩略图结果作废
    m_previewLoading = false;
    if (m_previewDoc) {
        delete m_previewDoc;
        m_previewDoc = nullptr;
    }
    if (m_previewLayout)
        clearLayoutItems(m_previewLayout);
    m_previewShown = 0;
    m_previewTotal = 0;
    if (m_previewMoreBtn) {
        m_previewMoreBtn->hide();
        m_previewMoreBtn->setEnabled(true);
    }
}

void BookDetailPage::refreshPreview()
{
    clearPreview();
    if (!m_previewCard)
        return;
    if (!m_book || m_book->type != BookType::Comic) {
        m_previewCard->hide();
        return;
    }
    // 多集漫画只预览当前选中的那一集，每集按自己的页数展示，不把整本合集拼成 60 页
    QList<BookFile> previewFiles;
    int episodeIdx = 0;
    for (int i = 0; i < m_files.size(); ++i) {
        if (m_selectedEpisodeFileId > 0 && m_files.at(i).id == m_selectedEpisodeFileId
                && ImportService::sourceExists(m_files.at(i))) {
            previewFiles.append(m_files.at(i));
            episodeIdx = i;
            break;
        }
    }
    if (previewFiles.isEmpty()) {
        for (int i = 0; i < m_files.size(); ++i) {
            if (ImportService::sourceExists(m_files.at(i))) {
                previewFiles.append(m_files.at(i));
                episodeIdx = i;
                break;
            }
        }
    }
    if (previewFiles.isEmpty()) {
        m_previewCard->hide();
        return;
    }
    auto *doc = new ComicSeries;
    QString error;
    const QString zipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
    if (!doc->open(previewFiles, zipEncoding, &error) || doc->pageCount() <= 0) {
        delete doc;
        m_previewCard->hide();
        return;
    }
    m_previewDoc = doc;
    m_previewTotal = doc->pageCount();
    m_previewShown = 0;
    const QString bookPart = m_files.size() > 1
            ? L10n::ui(QStringLiteral("第 %1 集 · 共 %2 页")).arg(episodeIdx + 1).arg(m_previewTotal)
            : L10n::ui(QStringLiteral("共 %1 页")).arg(m_previewTotal);
    if (m_previewTotal > kPreviewInitialPages) {
        m_previewSummary->setText(L10n::ui(QStringLiteral("%1 · 默认只展示前 %2 页，其余页面点下方按钮后分批加载"))
                                      .arg(bookPart).arg(kPreviewInitialPages));
        m_previewMoreBtn->hide();
    } else {
        m_previewSummary->setText(L10n::ui(QStringLiteral("%1 · 点击任意一页直接开始阅读")).arg(bookPart));
        m_previewMoreBtn->hide();
    }
    m_previewCard->show();
    startPreviewBatch(0, false);
}

void BookDetailPage::startPreviewBatch(int from, bool autoContinue)
{
    if (!m_previewDoc || !m_previewHost || !m_previewLayout || m_previewLoading)
        return;
    const int begin = qBound(0, from, m_previewTotal);
    const int end = qBound(begin, begin + kPreviewBatchSize, m_previewTotal);
    if (begin >= end)
        return;
    m_previewLoading = true;

    if (begin == 0 && !autoContinue) {
        m_previewMoreBtn->hide();
    } else {
        m_previewMoreBtn->setText(L10n::ui(QStringLiteral("正在加载第 %1–%2 页…")).arg(begin + 1).arg(end));
        m_previewMoreBtn->setEnabled(false);
        m_previewMoreBtn->show();
    }

    // 后台单线程一次只解码一小批（5 页），完成后一次性追加这一批卡片；
    // 不预先塞一批“加载中”占位再批量替换，避免整页重排和闪烁。
    QList<BookFile> files;
    int episodeIdx = 0;
    for (int i = 0; i < m_files.size(); ++i) {
        if (m_selectedEpisodeFileId > 0 && m_files.at(i).id == m_selectedEpisodeFileId
                && ImportService::sourceExists(m_files.at(i))) {
            files.append(m_files.at(i));
            episodeIdx = i;
            break;
        }
    }
    if (files.isEmpty()) {
        for (int i = 0; i < m_files.size(); ++i) {
            if (ImportService::sourceExists(m_files.at(i))) {
                files.append(m_files.at(i));
                episodeIdx = i;
                break;
            }
        }
    }
    if (files.isEmpty())
        return;
    const QString zipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
    const quint64 generation = m_previewGeneration;
    auto *watcher = new QFutureWatcher<QVector<QImage>>(this);
    connect(watcher, &QFutureWatcher<QVector<QImage>>::finished, this,
            [this, watcher, generation, begin, end, autoContinue, episodeIdx] {
        const QVector<QImage> images = watcher->result();
        watcher->deleteLater();
        if (generation != m_previewGeneration)
            return;
        m_previewLoading = false;

        m_previewHost->setUpdatesEnabled(false);
        for (int i = begin; i < end; ++i) {
            const QImage img = (i - begin) < images.size() ? images.at(i - begin) : QImage();
            auto *tile = new QFrame(m_previewHost);
            tile->setObjectName(QStringLiteral("PreviewTile"));
            tile->setProperty("previewPage", i + 1);
            tile->setAttribute(Qt::WA_Hover, true);
            tile->setCursor(Qt::PointingHandCursor);
            tile->setFixedWidth(142);
            tile->setToolTip(L10n::ui(QStringLiteral("第 %1 页 · 点击开始阅读")).arg(i + 1));
            tile->installEventFilter(this);
            auto *tl = new QVBoxLayout(tile);
            tl->setContentsMargins(6, 6, 6, 6);
            tl->setSpacing(5);

            auto *thumb = new QLabel(tile);
            thumb->setObjectName(QStringLiteral("PreviewThumb"));
            thumb->setFixedSize(128, 172);
            thumb->setAlignment(Qt::AlignCenter);
            thumb->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            if (img.isNull())
                thumb->setText(L10n::ui(QStringLiteral("无法读取")));
            else
                thumb->setPixmap(QPixmap::fromImage(img));
            tl->addWidget(thumb);

            auto *pageLabel = makeLabel(L10n::ui(QStringLiteral("第 %1 页")).arg(i + 1),
                                        QStringLiteral("PreviewPage"), tile);
            pageLabel->setAlignment(Qt::AlignCenter);
            pageLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            tl->addWidget(pageLabel);
            m_previewLayout->addWidget(tile);
        }
        m_previewHost->updateGeometry();
        m_previewHost->setUpdatesEnabled(true);
        m_previewHost->update();
        m_previewShown = end;

        if (end < m_previewTotal) {
            if (autoContinue) {
                const int nextBegin = end;
                const int nextEnd = qMin(m_previewTotal, nextBegin + kPreviewBatchSize);
                m_previewMoreBtn->setText(L10n::ui(QStringLiteral("正在加载第 %1–%2 页…"))
                                              .arg(nextBegin + 1).arg(nextEnd));
                m_previewMoreBtn->setEnabled(false);
                m_previewMoreBtn->show();
                QTimer::singleShot(0, this, [this, nextBegin, generation] {
                    if (generation == m_previewGeneration && !m_previewLoading)
                        startPreviewBatch(nextBegin, true);
                });
            } else {
                m_previewMoreBtn->setText(L10n::ui(QStringLiteral("显示其余 %1 页")).arg(m_previewTotal - end));
                m_previewMoreBtn->setEnabled(true);
                m_previewMoreBtn->show();
            }
        } else {
            m_previewMoreBtn->hide();
            m_previewSummary->setText(m_files.size() > 1
                    ? L10n::ui(QStringLiteral("第 %1 集 · 共 %2 页 · 点击任意一页直接开始阅读"))
                          .arg(episodeIdx + 1).arg(m_previewTotal)
                    : L10n::ui(QStringLiteral("共 %1 页 · 点击任意一页直接开始阅读")).arg(m_previewTotal));
        }
    });
    watcher->setFuture(QtConcurrent::run(&m_previewThumbPool, [files, zipEncoding, begin, end]() -> QVector<QImage> {
        QVector<QImage> result;
        ComicSeries series;
        QString error;
        if (!series.open(files, zipEncoding, &error))
            return result;
        result.reserve(end - begin);
        for (int page = begin; page < end; ++page) {
            const QImage raw = series.image(page, &error);
            if (raw.isNull()) {
                result.append(QImage());
                continue;
            }
            const QImage scaled = raw.scaled(128, 172, Qt::KeepAspectRatioByExpanding,
                                             Qt::SmoothTransformation);
            const int x = qMax(0, (scaled.width() - 128) / 2);
            const int y = qMax(0, (scaled.height() - 172) / 2);
            result.append(scaled.copy(x, y, 128, 172));
        }
        return result;
    }));
}

void BookDetailPage::showAllPreviewPages()
{
    if (!m_previewDoc || !m_previewMoreBtn || m_previewLoading)
        return;
    startPreviewBatch(m_previewShown, true);
}

void BookDetailPage::setFavoriteLevel(int level)
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const int target = qBound(0, level, 5);
    if (m_book->favoriteLevel == target)
        return;

    Book updated = *m_book;
    updated.favoriteLevel = target;
    QString error;
    if (!BookDao(*m_database).update(updated, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("保存评分失败：%1")).arg(error));
        refreshStars();
        return;
    }
    m_book->favoriteLevel = target;
    m_hoverStar = 0;
    refreshStars();
    emit bookChanged(m_bookId);
    emit messageRequested(target > 0 ? L10n::ui(QStringLiteral("已评分：%1 星")).arg(target)
                                      : L10n::ui(QStringLiteral("已重置评分")));
}

void BookDetailPage::toggleFavoriteShortcut()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const bool wasFavorite = m_book->favoriteLevel > 0;
    const int target = wasFavorite ? 0 : 5;
    Book updated = *m_book;
    updated.favoriteLevel = target;
    QString error;
    if (!BookDao(*m_database).update(updated, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("收藏失败：%1")).arg(error));
        return;
    }
    m_book->favoriteLevel = target;
    m_hoverStar = 0;
    refreshStars();
    emit bookChanged(m_bookId);
    emit messageRequested(wasFavorite
                          ? L10n::ui(QStringLiteral("已取消收藏：《%1》")).arg(m_book->title)
                          : L10n::ui(QStringLiteral("已收藏：《%1》")).arg(m_book->title));
}

void BookDetailPage::addToReadingListShortcut()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    ReadingDao reading(*m_database);
    m_inReadingList = reading.isInReadingList(m_bookId);
    refreshReadingListButton();
    if (m_inReadingList) {
        emit messageRequested(L10n::ui(QStringLiteral("《%1》已经在待读清单里了")).arg(m_book->title));
        return;
    }
    toggleReadingList();
}

void BookDetailPage::refreshReadingListButton()
{
    if (!m_wantBtn)
        return;
    m_wantBtn->setText(m_inReadingList ? L10n::ui(QStringLiteral("移出待读")) : L10n::ui(QStringLiteral("加入待读")));
    m_wantBtn->setToolTip(m_inReadingList ? L10n::ui(QStringLiteral("从待读清单移除这本书"))
                                          : L10n::ui(QStringLiteral("把这本书加入阅读页的待读清单")));
}

void BookDetailPage::toggleReadingList()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    ReadingDao reading(*m_database);
    QString error;
    const bool want = !m_inReadingList;
    const bool ok = want ? reading.addToReadingList(m_bookId, &error)
                         : reading.removeFromReadingList(m_bookId, &error);
    if (!ok) {
        emit messageRequested(L10n::ui(QStringLiteral("%1失败：%2"))
                              .arg(want ? L10n::ui(QStringLiteral("加入待读")) : L10n::ui(QStringLiteral("移出待读")), error));
        return;
    }
    m_inReadingList = reading.isInReadingList(m_bookId);
    refreshReadingListButton();
    emit bookChanged(m_bookId);
    emit messageRequested(m_inReadingList
                          ? L10n::ui(QStringLiteral("已加入待读清单：《%1》")).arg(m_book->title)
                          : L10n::ui(QStringLiteral("已移出待读清单：《%1》")).arg(m_book->title));
}

void BookDetailPage::togglePoolTag(const QString &name)
{
    for (const Tag &tag : m_tags) {
        if (tag.name.compare(name, Qt::CaseInsensitive) == 0) {
            removeTag(tag.id);
            return;
        }
    }
    // 内置大池的标签记作 genre；设置页自定义大池里的标签记作 custom
    const QString kind = (m_book && !TagCatalog::isBuiltinTag(m_book->type, name))
            ? QStringLiteral("custom") : QStringLiteral("genre");
    addTagByName(name, kind);
}

bool BookDetailPage::addTagByName(const QString &name, const QString &kind)
{
    if (!m_book || !m_database || !m_database->isOpen())
        return false;
    const QString clean = name.trimmed();
    if (clean.isEmpty())
        return false;
    if (isTagAttached(clean)) {
        emit messageRequested(L10n::ui(QStringLiteral("已经有这个标签了")));
        return false;
    }

    OrganizationDao org(*m_database);
    QString error;
    const qint64 tagId = org.ensureTag(clean, kind, &error);
    if (tagId <= 0) {
        emit messageRequested(L10n::ui(QStringLiteral("添加标签失败：%1")).arg(error));
        return false;
    }
    if (!org.addTagToBook(m_bookId, tagId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("添加标签失败：%1")).arg(error));
        return false;
    }
    refreshTags();
    emit bookChanged(m_bookId);
    emit messageRequested(L10n::ui(QStringLiteral("已添加标签「%1」")).arg(clean));
    return true;
}

void BookDetailPage::addCustomTag()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const QString name = m_customEdit->text().trimmed();
    if (name.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("请输入标签名")));
        m_customEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    if (isTagAttached(name)) {
        emit messageRequested(L10n::ui(QStringLiteral("已经有这个标签了")));
        m_customEdit->selectAll();
        m_customEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    if (addTagByName(name, QStringLiteral("custom"))) {
        m_customEdit->clear();
        m_customEdit->setFocus(Qt::OtherFocusReason);
    }
}

void BookDetailPage::removeTag(qint64 tagId)
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    QString tagName;
    for (const Tag &tag : m_tags) {
        if (tag.id == tagId) {
            tagName = tag.name;
            break;
        }
    }
    QString error;
    if (!OrganizationDao(*m_database).removeTagFromBook(m_bookId, tagId, &error)) {
        if (!error.isEmpty()) {
            emit messageRequested(L10n::ui(QStringLiteral("移除标签失败：%1")).arg(error));
            return;
        }
    }
    refreshTags();
    emit bookChanged(m_bookId);
    emit messageRequested(tagName.isEmpty() ? L10n::ui(QStringLiteral("已移除标签"))
                                            : L10n::ui(QStringLiteral("已移除标签「%1」")).arg(tagName));
}

void BookDetailPage::revealInFolder()
{
    QString path;
    if (!m_files.isEmpty())
        path = QDir::cleanPath(m_files.first().path);
    if (path.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("没有可显示的本地文件")));
        return;
    }
    if (!QFileInfo::exists(path)) {
        emit messageRequested(L10n::ui(QStringLiteral("文件不存在：%1")).arg(QDir::toNativeSeparators(path)));
        return;
    }
#ifdef Q_OS_WIN
    if (QFileInfo(path).isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else {
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                { QStringLiteral("/select,") + QDir::toNativeSeparators(path) });
    }
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).isDir() ? path
                                                                         : QFileInfo(path).absolutePath()));
#endif
}

void BookDetailPage::toggleEpisodePanel()
{
    if (!m_episodePanel)
        return;
    if (m_episodePanel->isVisible()) {
        m_episodePanel->hide();
        return;
    }
    refreshEpisodePanel();
    m_episodePanel->show();
}

void BookDetailPage::refreshEpisodePanel()
{
    if (!m_episodePanel || !m_episodeRowsLayout || !m_episodeRowsHost || !m_database || !m_book)
        return;
    if (m_book->type != BookType::Comic || m_files.size() <= 1) {
        m_episodePanel->hide();
        return;
    }
    for (int k = 0; k < m_episodeViewBtns.size(); ++k)
        m_episodeViewBtns.at(k)->setChecked(k == m_episodeViewMode);
    const bool episodesOrdered = m_book->episodeKind == CollectionKind::Ordered;
    for (int k = 0; k < m_episodeKindBtns.size(); ++k)
        m_episodeKindBtns.at(k)->setChecked((k == 0) == episodesOrdered);
    // 无序分集：标题直接显示名称、不显示集号，也不需要胶囊「紧凑」视图
    if (!episodesOrdered && m_episodeViewMode == 0) {
        m_episodeViewMode = 1;
        for (int k = 0; k < m_episodeViewBtns.size(); ++k)
            m_episodeViewBtns.at(k)->setChecked(k == m_episodeViewMode);
    }
    if (!m_episodeViewBtns.isEmpty())
        m_episodeViewBtns.at(0)->setVisible(episodesOrdered);

    const QList<Chapter> chapters = ChapterDao(*m_database).listByBook(m_bookId);
    const QRegularExpression ordinalTitleRe(QStringLiteral("^(第\\s*\\d+\\s*[集话話卷]|\\d+)$"));
    auto titleFor = [chapters, episodesOrdered, ordinalTitleRe](const BookFile &file, int index) {
        const QFileInfo fi(file.path);
        const QString name = file.kind == FileKind::Folder ? fi.fileName() : fi.completeBaseName();
        const QString fileName = name.trimmed().isEmpty() ? fi.fileName().trimmed() : name.trimmed();
        for (const Chapter &c : chapters) {
            if (c.fileId == file.id && !c.title.trimmed().isEmpty()
                    && c.title != QStringLiteral("全一话")) {
                const QString ct = c.title.trimmed();
                // 无序分集不显示「第 N 集」这类自动序号：直接用文件名标题
                if (!episodesOrdered && ordinalTitleRe.match(ct).hasMatch() && !fileName.isEmpty())
                    return fileName;
                return ct;
            }
        }
        if (!fileName.isEmpty())
            return fileName;
        return episodesOrdered ? L10n::ui(QStringLiteral("第 %1 集")).arg(index + 1)
                               : L10n::ui(QStringLiteral("未命名"));
    };
    auto pagesFor = [chapters](const BookFile &file) {
        for (const Chapter &c : chapters) {
            if (c.fileId == file.id && c.wordCount > 0)
                return c.wordCount;
        }
        return 0;
    };
    int selectedIndex = -1;
    for (int i = 0; i < m_files.size(); ++i) {
        if (m_files.at(i).id == m_selectedEpisodeFileId) {
            selectedIndex = i;
            break;
        }
    }
    if (selectedIndex < 0) {
        selectedIndex = 0;
        m_selectedEpisodeFileId = m_files.first().id;
    }

    // 分集首图缩略图：后台线程读取解码，界面只应用结果，避免切换视图时一卡一卡。
    // 卡片与封面缩略图都按完整页面等比缩放居中显示（不裁切），横竖长条、跨页等
    // 任意比例都能尽量看到全貌；原始解码时就缩到统一最大框，避免一次列出全部
    // 分集时把整张原图都留在内存里。
    const QSize episodeThumbDecodeBox(300, 360);
    auto applyPixmapToLabel = [](QLabel *label, const QPixmap &src, const QSize &size) {
        if (!label)
            return;
        if (src.isNull()) {
            label->setPixmap(QPixmap());
            label->setText(L10n::ui(QStringLiteral("无封面")));
            label->setProperty("empty", true);
            return;
        }
        const QPixmap scaled = src.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        label->setProperty("empty", false);
        label->setPixmap(scaled);
    };
    const QString thumbZipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
    auto scheduleThumb = [this, applyPixmapToLabel, thumbZipEncoding, episodeThumbDecodeBox](QLabel *label, const BookFile &file, const QSize &size) {
        if (m_episodeThumbCache.contains(file.id)) {
            applyPixmapToLabel(label, m_episodeThumbCache.value(file.id), size);
            return;
        }
        QPointer<QLabel> guard(label);
        const qint64 fid = file.id;
        auto *watcher = new QFutureWatcher<QImage>(this);
        connect(watcher, &QFutureWatcher<QImage>::finished, this,
                [this, watcher, guard, fid, size, applyPixmapToLabel] {
            const QImage img = watcher->result();
            watcher->deleteLater();
            const QPixmap px = img.isNull() ? QPixmap() : QPixmap::fromImage(img);
            m_episodeThumbCache.insert(fid, px);
            if (guard)
                applyPixmapToLabel(guard.data(), px, size);
        });
        watcher->setFuture(QtConcurrent::run(&m_episodeThumbPool, [file, thumbZipEncoding, episodeThumbDecodeBox]() -> QImage {
            ComicDocument doc;
            QString err;
            if (doc.open(file, thumbZipEncoding, &err) && doc.pageCount() > 0)
                return doc.thumbnail(0, episodeThumbDecodeBox, nullptr, &err);
            return QImage();
        }));
    };
    auto doMove = [this](qint64 fid, int delta) {
        QString error;
        if (!ImportService(*m_database, m_settings ? m_settings->libraryRoot() : QString(), ImportOptions())
                .moveEpisode(m_bookId, fid, delta, &error))
            emit messageRequested(L10n::ui(QStringLiteral("调整顺序失败：%1")).arg(error));
        m_files = FileDao(*m_database).listByBook(m_bookId);
        refreshPreview();
        refreshEpisodePanel();
        emit bookChanged(m_bookId);
    };
    auto doDetach = [this](qint64 fid) { detachEpisode(fid); };
    auto doRename = [this](qint64 fid, const QString &raw, QLabel *titleLabel) {
        const QString newName = raw.trimmed();
        if (newName.isEmpty()) {
            emit messageRequested(L10n::ui(QStringLiteral("分集名称不能为空")));
            return false;
        }
        QString error;
        if (!ImportService(*m_database, m_settings ? m_settings->libraryRoot() : QString(), ImportOptions())
                .renameEpisode(m_bookId, fid, newName, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("改名失败：%1")).arg(error));
            return false;
        }
        if (titleLabel)
            titleLabel->setText(newName);
        refreshEpisodePanel();
        emit bookChanged(m_bookId);
        emit messageRequested(L10n::ui(QStringLiteral("已把这一集改名为「%1」")).arg(newName));
        return true;
    };
    auto makeBarBtn = [](const QString &text, const QString &tip, QWidget *parent) {
        auto *b = new QPushButton(text, parent);
        b->setObjectName(QStringLiteral("EpisodeBarBtn"));
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedHeight(24);
        b->setToolTip(tip);
        return b;
    };

    auto currentSelectionIndex = [this]() -> int {
        for (int i = 0; i < m_files.size(); ++i) {
            if (m_files.at(i).id == m_selectedEpisodeFileId)
                return i;
        }
        return m_files.isEmpty() ? -1 : 0;
    };
    auto currentSelectionFileId = [this, currentSelectionIndex]() -> qint64 {
        const int idx = currentSelectionIndex();
        return idx >= 0 ? m_files.at(idx).id : -1;
    };

    // 图一 / 图三的选中集操作条：左侧显示当前选中集，右侧是上移/下移/改名/移出
    auto buildSelectedBar = [&](QWidget *parent) -> QWidget * {
        const BookFile &sel = m_files.at(selectedIndex);
        auto *bar = new QFrame(parent);
        bar->setObjectName(QStringLiteral("EpisodeSelectedBar"));
        auto *bl = new QHBoxLayout(bar);
        bl->setContentsMargins(2, 6, 0, 0);
        bl->setSpacing(8);
        auto *infoCol = new QVBoxLayout;
        infoCol->setContentsMargins(0, 0, 0, 0);
        infoCol->setSpacing(2);
        auto *title = makeLabel(titleFor(sel, selectedIndex), QStringLiteral("EpisodeBarTitle"), bar);
        infoCol->addWidget(title);
        const QString selMeta = episodesOrdered
                ? L10n::ui(QStringLiteral("第 %1 集 · %2 · %3 页"))
                      .arg(selectedIndex + 1)
                      .arg(sel.kind == FileKind::Folder ? L10n::ui(QStringLiteral("文件夹")) : QStringLiteral("CBZ"))
                      .arg(pagesFor(sel))
                : L10n::ui(QStringLiteral("%1 · %2 页"))
                      .arg(sel.kind == FileKind::Folder ? L10n::ui(QStringLiteral("文件夹")) : QStringLiteral("CBZ"))
                      .arg(pagesFor(sel));
        auto *meta = makeLabel(selMeta, QStringLiteral("EpisodeMeta"), bar);
        infoCol->addWidget(meta);
        auto *editRow = new QWidget(bar);
        editRow->setObjectName(QStringLiteral("EpisodeHost"));
        auto *el = new QHBoxLayout(editRow);
        el->setContentsMargins(0, 2, 0, 0);
        el->setSpacing(6);
        auto *edit = new QLineEdit(editRow);
        edit->setObjectName(QStringLiteral("EpisodeEdit"));
        edit->setText(titleFor(sel, selectedIndex));
        edit->setFixedHeight(28);
        edit->setMaximumWidth(320);
        auto *saveBtn = new QPushButton(L10n::ui(QStringLiteral("保存")), editRow);
        saveBtn->setObjectName(QStringLiteral("PrimarySmallBtn"));
        saveBtn->setCursor(Qt::PointingHandCursor);
        saveBtn->setFocusPolicy(Qt::NoFocus);
        saveBtn->setFixedHeight(26);
        auto *cancelBtn = makeBarBtn(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("取消改名")), editRow);
        cancelBtn->setFixedHeight(26);
        el->addWidget(edit, 1);
        el->addWidget(saveBtn);
        el->addWidget(cancelBtn);
        editRow->hide();
        infoCol->addWidget(editRow);
        bl->addLayout(infoCol, 1);

        auto *upBtn = makeBarBtn(L10n::ui(QStringLiteral("↑ 上移")), L10n::ui(QStringLiteral("与上一集交换顺序")), bar);
        upBtn->setProperty("episodeBarRole", QStringLiteral("up"));
        upBtn->setVisible(true);
        upBtn->setEnabled(selectedIndex > 0);
        auto *downBtn = makeBarBtn(L10n::ui(QStringLiteral("↓ 下移")), L10n::ui(QStringLiteral("与下一集交换顺序")), bar);
        downBtn->setProperty("episodeBarRole", QStringLiteral("down"));
        downBtn->setVisible(true);
        downBtn->setEnabled(selectedIndex + 1 < m_files.size());
        auto *renameBtn = makeBarBtn(L10n::ui(QStringLiteral("改名")), L10n::ui(QStringLiteral("修改这一集在列表中显示的名称")), bar);
        renameBtn->setProperty("episodeBarRole", QStringLiteral("rename"));
        auto *outBtn = makeBarBtn(L10n::ui(QStringLiteral("移出")), L10n::ui(QStringLiteral("移出为独立书籍；不会删除文件")), bar);
        outBtn->setProperty("episodeBarRole", QStringLiteral("out"));
        connect(upBtn, &QPushButton::clicked, this, [doMove, currentSelectionFileId] {
            const qint64 id = currentSelectionFileId();
            if (id > 0)
                doMove(id, -1);
        });
        connect(downBtn, &QPushButton::clicked, this, [doMove, currentSelectionFileId] {
            const qint64 id = currentSelectionFileId();
            if (id > 0)
                doMove(id, 1);
        });
        connect(outBtn, &QPushButton::clicked, this, [doDetach, currentSelectionFileId] {
            const qint64 id = currentSelectionFileId();
            if (id > 0)
                doDetach(id);
        });
        connect(renameBtn, &QPushButton::clicked, this, [title, meta, editRow, edit, renameBtn, upBtn, downBtn, outBtn] {
            title->hide();
            meta->hide();
            renameBtn->hide();
            upBtn->hide();
            downBtn->hide();
            outBtn->hide();
            editRow->show();
            edit->setFocus();
            edit->selectAll();
        });
        auto finishEdit = [title, meta, editRow, renameBtn, upBtn, downBtn, outBtn] {
            editRow->hide();
            title->show();
            meta->show();
            renameBtn->show();
            upBtn->show();
            downBtn->show();
            outBtn->show();
        };
        connect(saveBtn, &QPushButton::clicked, this, [doRename, currentSelectionFileId, edit, title] {
            doRename(currentSelectionFileId(), edit->text(), title);
        });
        connect(edit, &QLineEdit::returnPressed, this, [doRename, currentSelectionFileId, edit, title] {
            doRename(currentSelectionFileId(), edit->text(), title);
        });
        connect(cancelBtn, &QPushButton::clicked, this, finishEdit);
        bl->addWidget(upBtn);
        bl->addWidget(downBtn);
        bl->addWidget(renameBtn);
        bl->addWidget(outBtn);
        return bar;
    };

    m_episodePanel->setUpdatesEnabled(false);
    m_episodePanel->show();
    m_episodeSummary->setText(L10n::ui(QStringLiteral("%1 集 · %2"))
                              .arg(m_files.size())
                              .arg(episodesOrdered ? L10n::ui(QStringLiteral("有序分集")) : L10n::ui(QStringLiteral("无序分集"))));
    clearLayoutItems(m_episodeRowsLayout);

    // 卡片 / 封面视图不再按固定集数截断：始终生成全部分集。
    // 卡片视图改成「两行高度 + 第三行露出一部分并渐隐」的内部纵向滚动区，
    // 封面视图横向滚动、右侧渐隐；两者都直接滑动浏览，不再需要展开 / 收起按钮。

    if (m_episodeViewMode == 0) {
        // 图一（默认）：胶囊式分集选择行 + 当前选中集操作条
        auto *chipsHost = new QWidget(m_episodeRowsHost);
        chipsHost->setObjectName(QStringLiteral("EpisodeHost"));
        auto *flow = new FlowLayout(chipsHost, 10, 10);
        flow->setContentsMargins(0, 0, 0, 0);
        for (int i = 0; i < m_files.size(); ++i) {
            const BookFile &file = m_files.at(i);
            const bool selected = (i == selectedIndex);
            const qint64 fid = file.id;
            auto *pill = new QPushButton(chipsHost);
            pill->setObjectName(QStringLiteral("EpisodePill"));
            pill->setProperty("episodeFileId", fid);
            pill->setProperty("selected", selected);
            // 不用 QPushButton 自带的 checkable 切换：双击时第一次点击会把已选中的胶囊
            // 反选掉，白字落在浅底上像消失了一样；选中态只由 selected 属性控制
            pill->setCheckable(false);
            pill->setCursor(Qt::PointingHandCursor);
            pill->setFocusPolicy(Qt::NoFocus);
            pill->setFixedHeight(40);
            pill->setMinimumWidth(82);
            pill->setToolTip(L10n::ui(QStringLiteral("单击选中，双击从这一集开始阅读")));
            pill->installEventFilter(this);
            auto *pl = new QVBoxLayout(pill);
            pl->setContentsMargins(10, 4, 8, 2);
            pl->setSpacing(0);
            auto *main = new QLabel(L10n::ui(QStringLiteral("第%1集")).arg(i + 1), pill);
            main->setObjectName(QStringLiteral("EpisodePillMain"));
            main->setAlignment(Qt::AlignCenter);
            main->setAttribute(Qt::WA_TransparentForMouseEvents);
            Theme::setStyle(main, selected ? QStringLiteral("color:#fbfaf6;font-size:13px;font-weight:600;background:transparent;")
                                         : QStringLiteral("color:#6b5a48;font-size:13px;font-weight:600;background:transparent;"));
            auto *sub = new QLabel(pagesFor(file) > 0 ? QStringLiteral("%1P").arg(pagesFor(file)) : QString(), pill);
            sub->setObjectName(QStringLiteral("EpisodePillSub"));
            sub->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            sub->setAttribute(Qt::WA_TransparentForMouseEvents);
            Theme::setStyle(sub, selected ? QStringLiteral("color:#f3e2cc;font-size:9px;background:transparent;")
                                        : QStringLiteral("color:#a39a8a;font-size:9px;background:transparent;"));
            pl->addWidget(main);
            pl->addWidget(sub, 0, Qt::AlignRight);
            connect(pill, &QPushButton::clicked, this, [this, fid] {
                if (m_selectedEpisodeFileId == fid)
                    return;
                m_selectedEpisodeFileId = fid;
                if (m_applyEpisodeSelection)
                    m_applyEpisodeSelection();
            });
            flow->addWidget(pill);
        }
        m_episodeRowsLayout->addWidget(chipsHost);
        m_episodeRowsLayout->addWidget(buildSelectedBar(m_episodeRowsHost));
    } else if (m_episodeViewMode == 1) {
        // 图二：带封面缩略图的四列卡片网格。不限制集数：区域固定为两行高度，
        // 第三行从底部开始渐隐；全部分集直接放在内部纵向滚动区里，滚轮 / 触控板即可浏览。
        auto *fadeHost = new EpisodeFadeHost(EpisodeFadeOverlay::Bottom, m_episodeRowsHost);
        auto *scroll = new QScrollArea(fadeHost);
        scroll->setObjectName(QStringLiteral("EpisodeCardScroll"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->installEventFilter(this);
        scroll->viewport()->installEventFilter(this);
        fadeHost->contentLayout()->addWidget(scroll);
        auto *gridHost = new QWidget;
        gridHost->setObjectName(QStringLiteral("EpisodeHost"));
        auto *grid = new QGridLayout(gridHost);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(kEpisodeCardGap);
        grid->setVerticalSpacing(kEpisodeCardGap);
        int rowHeight = 0;
        QWidget *selectedCard = nullptr;
        for (int i = 0; i < m_files.size(); ++i) {
            const BookFile &file = m_files.at(i);
            const bool selected = (i == selectedIndex);
            const qint64 fid = file.id;
            auto *card = new ClickableEpisodeCard(gridHost);
            card->setObjectName(QStringLiteral("EpisodeCard"));
            card->setProperty("episodeFileId", fid);
            card->setProperty("selected", selected);
            card->setCursor(Qt::PointingHandCursor);
            card->setToolTip(L10n::ui(QStringLiteral("单击选中，双击从这一集开始阅读")));
            card->installEventFilter(this);
            if (selected)
                selectedCard = card;
            auto *cl = new QVBoxLayout(card);
            cl->setContentsMargins(12, 10, 12, 8);
            cl->setSpacing(8);
            auto *top = new QHBoxLayout;
            top->setSpacing(12);
            auto *thumb = new QLabel(card);
            thumb->setObjectName(QStringLiteral("EpisodeCardThumb"));
            thumb->setFixedSize(68, 68);
            thumb->setAlignment(Qt::AlignCenter);
            scheduleThumb(thumb, file, QSize(68, 68));
            top->addWidget(thumb);
            auto *info = new QVBoxLayout;
            info->setContentsMargins(0, 0, 0, 0);
            info->setSpacing(1);
            auto *idx = makeLabel(QStringLiteral("%1").arg(i + 1, 2, 10, QLatin1Char('0')),
                                  QStringLiteral("EpisodeCardIndex"), card);
            idx->setVisible(episodesOrdered);
            info->addWidget(idx);
            const QString rawTitle = titleFor(file, i);
            auto *title = makeLabel(QFontMetrics(font()).elidedText(rawTitle, Qt::ElideRight, 150),
                                    QStringLiteral("EpisodeCardTitle"), card);
            title->setToolTip(rawTitle);
            info->addWidget(title);
            const QString metaText = pagesFor(file) > 0 ? L10n::ui(QStringLiteral("%1页")).arg(pagesFor(file))
                                                        : (file.kind == FileKind::Folder ? L10n::ui(QStringLiteral("文件夹")) : L10n::ui(QStringLiteral("漫画")));
            info->addWidget(makeLabel(metaText, QStringLiteral("EpisodeMeta"), card));
            auto *editRow = new QWidget(card);
            editRow->setObjectName(QStringLiteral("EpisodeHost"));
            auto *el = new QHBoxLayout(editRow);
            el->setContentsMargins(0, 0, 0, 0);
            el->setSpacing(4);
            auto *edit = new QLineEdit(editRow);
            edit->setObjectName(QStringLiteral("EpisodeEdit"));
            edit->setFixedHeight(26);
            edit->setText(rawTitle);
            auto *saveBtn = makeBarBtn(L10n::ui(QStringLiteral("保存")), L10n::ui(QStringLiteral("保存分集名称")), editRow);
            saveBtn->setObjectName(QStringLiteral("PrimarySmallBtn"));
            saveBtn->setFixedHeight(26);
            auto *cancelBtn = makeBarBtn(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("取消改名")), editRow);
            cancelBtn->setFixedHeight(26);
            el->addWidget(edit, 1);
            el->addWidget(saveBtn);
            el->addWidget(cancelBtn);
            editRow->hide();
            info->addWidget(editRow);
            top->addLayout(info, 1);
            cl->addLayout(top);

            auto *acts = new QHBoxLayout;
            acts->setSpacing(2);
            acts->addStretch(1);
            auto *upBtn = makeBarBtn(L10n::ui(QStringLiteral("↑ 上移")), L10n::ui(QStringLiteral("与上一集交换顺序")), card);
            upBtn->setObjectName(QStringLiteral("EpisodeCardBtn"));
            upBtn->setEnabled(i > 0);
            auto *downBtn = makeBarBtn(L10n::ui(QStringLiteral("↓ 下移")), L10n::ui(QStringLiteral("与下一集交换顺序")), card);
            downBtn->setObjectName(QStringLiteral("EpisodeCardBtn"));
            downBtn->setEnabled(i + 1 < m_files.size());
            auto *renameBtn = makeBarBtn(L10n::ui(QStringLiteral("改名")), L10n::ui(QStringLiteral("修改分集名称")), card);
            renameBtn->setObjectName(QStringLiteral("EpisodeCardBtn"));
            auto *outBtn = makeBarBtn(L10n::ui(QStringLiteral("移出")), L10n::ui(QStringLiteral("移出为独立书籍；不会删除文件")), card);
            outBtn->setObjectName(QStringLiteral("EpisodeCardBtn"));
            for (QPushButton *b : {upBtn, downBtn, renameBtn, outBtn}) {
                b->setFixedHeight(24);
                acts->addWidget(b);
            }
            cl->addLayout(acts);
            connect(upBtn, &QPushButton::clicked, this, [doMove, fid] { doMove(fid, -1); });
            connect(downBtn, &QPushButton::clicked, this, [doMove, fid] { doMove(fid, 1); });
            connect(outBtn, &QPushButton::clicked, this, [doDetach, fid] { doDetach(fid); });
            connect(renameBtn, &QPushButton::clicked, this, [title, editRow, edit] {
                title->hide();
                editRow->show();
                edit->setFocus();
                edit->selectAll();
            });
            auto finishEdit = [title, editRow] { editRow->hide(); title->show(); };
            connect(saveBtn, &QPushButton::clicked, this, [doRename, fid, edit, title, finishEdit] {
                if (doRename(fid, edit->text(), title))
                    finishEdit();
            });
            connect(edit, &QLineEdit::returnPressed, this, [doRename, fid, edit, title, finishEdit] {
                if (doRename(fid, edit->text(), title))
                    finishEdit();
            });
            connect(cancelBtn, &QPushButton::clicked, this, finishEdit);
            card->clicked = [this, fid] {
                if (m_selectedEpisodeFileId == fid)
                    return;
                m_selectedEpisodeFileId = fid;
                if (m_applyEpisodeSelection)
                    m_applyEpisodeSelection();
            };
            // 固定卡片高度，避免 sizeHint 与实际布局高度不一致时滚动区把卡片底部的操作行裁掉。
            card->ensurePolished();
            cl->activate();
            const int cardH = qMax(cl->sizeHint().height(), cl->minimumSize().height()) + 2;
            card->setFixedHeight(cardH);
            rowHeight = qMax(rowHeight, cardH);
            grid->addWidget(card, i / kEpisodeCardColumns, i % kEpisodeCardColumns);
        }
        for (int col = 0; col < kEpisodeCardColumns; ++col)
            grid->setColumnStretch(col, 1);
        const int rowCount = (m_files.size() + kEpisodeCardColumns - 1) / kEpisodeCardColumns;
        const int rowsShown = qMin(2, rowCount);
        const bool hasMoreRows = rowCount > 2;
        const int viewportH = rowHeight * rowsShown + kEpisodeCardGap * qMax(0, rowsShown - 1)
                + (hasMoreRows ? kEpisodeCardRowPeek : 0);
        scroll->setFixedHeight(qMax(rowHeight, viewportH));
        scroll->setWidget(gridHost);
        QScrollBar *cardBar = scroll->verticalScrollBar();
        auto refreshCardFade = [fadeHost, cardBar]() {
            fadeHost->setFadeVisible(cardBar && cardBar->maximum() > 0 && cardBar->value() < cardBar->maximum());
        };
        connect(cardBar, &QScrollBar::valueChanged, fadeHost, [refreshCardFade](int) { refreshCardFade(); });
        connect(cardBar, &QScrollBar::rangeChanged, fadeHost, [refreshCardFade](int, int) { refreshCardFade(); });
        fadeHost->setFadeVisible(hasMoreRows);
        QTimer::singleShot(0, fadeHost, refreshCardFade);
        if (selectedCard)
            QTimer::singleShot(0, scroll, [scroll, selectedCard]() { scroll->ensureWidgetVisible(selectedCard, 0, 0); });
        m_episodeRowsLayout->addWidget(fadeHost);
    } else {
        // 图三：横向封面大卡片。不限制集数：全部封面都在这一条横向滚动区里，右侧渐隐；
        // 滚轮 / 按住拖动即可直接滑动，不需要展开按钮。
        auto *fadeHost = new EpisodeFadeHost(EpisodeFadeOverlay::Right, m_episodeRowsHost);
        auto *scroll = new QScrollArea(fadeHost);
        scroll->setObjectName(QStringLiteral("EpisodeCoverScroll"));
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setFixedHeight(258);
        scroll->installEventFilter(this);
        scroll->viewport()->installEventFilter(this);
        fadeHost->contentLayout()->addWidget(scroll);
        auto *host = new QWidget;
        host->setObjectName(QStringLiteral("EpisodeHost"));
        auto *hl = new QHBoxLayout(host);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(12);
        QWidget *selectedCard = nullptr;
        for (int i = 0; i < m_files.size(); ++i) {
            const BookFile &file = m_files.at(i);
            const bool selected = (i == selectedIndex);
            const qint64 fid = file.id;
            auto *card = new ClickableEpisodeCard(host);
            card->setObjectName(QStringLiteral("EpisodeCoverCard"));
            card->setProperty("episodeFileId", fid);
            card->setProperty("selected", selected);
            card->setCursor(Qt::PointingHandCursor);
            card->setToolTip(L10n::ui(QStringLiteral("单击选中，双击从这一集开始阅读")));
            card->installEventFilter(this);
            if (selected)
                selectedCard = card;
            card->setFixedWidth(166);
            auto *cl = new QVBoxLayout(card);
            cl->setContentsMargins(8, 8, 8, 10);
            cl->setSpacing(3);
            auto *cover = new QLabel(card);
            cover->setObjectName(QStringLiteral("EpisodeCoverThumb"));
            cover->setFixedSize(150, 182);
            cover->setAlignment(Qt::AlignCenter);
            scheduleThumb(cover, file, QSize(150, 182));
            cl->addWidget(cover);
            auto *idx = makeLabel(QStringLiteral("%1").arg(i + 1, 2, 10, QLatin1Char('0')),
                                  QStringLiteral("EpisodeCoverIndex"), card);
            idx->setProperty("selected", selected);
            idx->setVisible(episodesOrdered);
            if (selected)
                Theme::setStyle(idx, QStringLiteral("color:#fbfaf6;background:transparent;"));
            cl->addWidget(idx);
            const QString rawTitle = titleFor(file, i);
            auto *title = makeLabel(QFontMetrics(font()).elidedText(rawTitle, Qt::ElideRight, 145),
                                    QStringLiteral("EpisodeCoverTitle"), card);
            title->setProperty("selected", selected);
            if (selected)
                Theme::setStyle(title, QStringLiteral("color:#fbfaf6;background:transparent;"));
            title->setToolTip(rawTitle);
            cl->addWidget(title);
            auto *meta = makeLabel(pagesFor(file) > 0 ? L10n::ui(QStringLiteral("%1 页")).arg(pagesFor(file)) : L10n::ui(QStringLiteral("漫画")),
                                   QStringLiteral("EpisodeCoverMeta"), card);
            meta->setProperty("selected", selected);
            if (selected)
                Theme::setStyle(meta, QStringLiteral("color:#f1dfc9;background:transparent;"));
            cl->addWidget(meta);
            card->clicked = [this, fid] {
                if (m_selectedEpisodeFileId == fid)
                    return;
                m_selectedEpisodeFileId = fid;
                if (m_applyEpisodeSelection)
                    m_applyEpisodeSelection();
            };
            hl->addWidget(card);
        }
        hl->addStretch(1);
        scroll->setWidget(host);
        QScrollBar *coverBar = scroll->horizontalScrollBar();
        auto refreshCoverFade = [fadeHost, coverBar]() {
            fadeHost->setFadeVisible(coverBar && coverBar->maximum() > 0 && coverBar->value() < coverBar->maximum());
        };
        connect(coverBar, &QScrollBar::valueChanged, fadeHost, [refreshCoverFade](int) { refreshCoverFade(); });
        connect(coverBar, &QScrollBar::rangeChanged, fadeHost, [refreshCoverFade](int, int) { refreshCoverFade(); });
        fadeHost->setFadeVisible(true);
        QTimer::singleShot(0, fadeHost, refreshCoverFade);
        if (selectedCard)
            QTimer::singleShot(0, scroll, [scroll, selectedCard]() { scroll->ensureWidgetVisible(selectedCard, 0, 0); });
        m_episodeRowsLayout->addWidget(fadeHost);
        m_episodeRowsLayout->addWidget(buildSelectedBar(m_episodeRowsHost));
    }

    // 选中态刷新：只改现有控件属性 / 文字，不重建整个分集面板，单击不闪、双击也能稳定命中
    m_applyEpisodeSelection = [this, currentSelectionIndex, titleFor, pagesFor, episodesOrdered]() {
        const int selIdx = currentSelectionIndex();
        if (selIdx < 0 || selIdx >= m_files.size())
            return;
        const BookFile &sel = m_files.at(selIdx);
        const qint64 selId = sel.id;

        const QList<QWidget *> epWidgets = m_episodePanel->findChildren<QWidget *>();
        for (QWidget *w : epWidgets) {
            const QVariant idVar = w->property("episodeFileId");
            if (!idVar.isValid())
                continue;
            const bool isSelected = (idVar.toLongLong() == selId);
            w->setProperty("selected", isSelected);
            if (auto *pill = qobject_cast<QPushButton *>(w)) {
                pill->setCheckable(false);
                for (QLabel *lab : pill->findChildren<QLabel *>()) {
                    if (lab->objectName() == QLatin1String("EpisodePillMain")) {
                        Theme::setStyle(lab, isSelected
                                ? QStringLiteral("color:#fbfaf6;font-size:13px;font-weight:600;background:transparent;")
                                : QStringLiteral("color:#6b5a48;font-size:13px;font-weight:600;background:transparent;"));
                    } else if (lab->objectName() == QLatin1String("EpisodePillSub")) {
                        Theme::setStyle(lab, isSelected
                                ? QStringLiteral("color:#f3e2cc;font-size:9px;background:transparent;")
                                : QStringLiteral("color:#a39a8a;font-size:9px;background:transparent;"));
                    }
                }
            } else {
                for (QLabel *lab : w->findChildren<QLabel *>()) {
                    const QString name = lab->objectName();
                    if (name == QLatin1String("EpisodeCoverIndex")) {
                        lab->setProperty("selected", isSelected);
                        Theme::setStyle(lab, isSelected ? QStringLiteral("color:#fbfaf6;background:transparent;")
                                                      : QString());
                    } else if (name == QLatin1String("EpisodeCoverTitle")) {
                        lab->setProperty("selected", isSelected);
                        Theme::setStyle(lab, isSelected ? QStringLiteral("color:#fbfaf6;background:transparent;")
                                                      : QString());
                    } else if (name == QLatin1String("EpisodeCoverMeta")) {
                        lab->setProperty("selected", isSelected);
                        Theme::setStyle(lab, isSelected ? QStringLiteral("color:#f1dfc9;background:transparent;")
                                                      : QString());
                    }
                    lab->style()->unpolish(lab);
                    lab->style()->polish(lab);
                    lab->update();
                }
            }
            w->style()->unpolish(w);
            w->style()->polish(w);
            w->update();
        }

        if (auto *bar = m_episodePanel->findChild<QFrame *>(QStringLiteral("EpisodeSelectedBar"))) {
            if (auto *title = bar->findChild<QLabel *>(QStringLiteral("EpisodeBarTitle")))
                title->setText(titleFor(sel, selIdx));
            if (auto *meta = bar->findChild<QLabel *>(QStringLiteral("EpisodeMeta"))) {
                const QString metaText = episodesOrdered
                        ? L10n::ui(QStringLiteral("第 %1 集 · %2 · %3 页"))
                              .arg(selIdx + 1)
                              .arg(sel.kind == FileKind::Folder ? L10n::ui(QStringLiteral("文件夹")) : QStringLiteral("CBZ"))
                              .arg(pagesFor(sel))
                        : L10n::ui(QStringLiteral("%1 · %2 页"))
                              .arg(sel.kind == FileKind::Folder ? L10n::ui(QStringLiteral("文件夹")) : QStringLiteral("CBZ"))
                              .arg(pagesFor(sel));
                meta->setText(metaText);
            }
            QWidget *editRow = nullptr;
            if (auto *edit = bar->findChild<QLineEdit *>(QStringLiteral("EpisodeEdit"))) {
                edit->setText(titleFor(sel, selIdx));
                editRow = edit->parentWidget();
            }
            if (editRow)
                editRow->hide();
            if (auto *title = bar->findChild<QLabel *>(QStringLiteral("EpisodeBarTitle")))
                title->show();
            if (auto *meta = bar->findChild<QLabel *>(QStringLiteral("EpisodeMeta")))
                meta->show();
            for (QPushButton *btn : bar->findChildren<QPushButton *>(QStringLiteral("EpisodeBarBtn"))) {
                const QString role = btn->property("episodeBarRole").toString();
                if (role.isEmpty())
                    continue;
                btn->show();
                if (role == QLatin1String("up"))
                    btn->setEnabled(selIdx > 0);
                else if (role == QLatin1String("down"))
                    btn->setEnabled(selIdx + 1 < m_files.size());
            }
        }
        // 选中哪一集，下面的全本预览就切到哪一集（只显示这一集自己的页面）
        refreshPreview();
    };

    m_episodePanel->setUpdatesEnabled(true);
    m_episodePanel->updateGeometry();
}

void BookDetailPage::importEpisodeFile()
{
    if (!m_database || !m_book || m_book->type != BookType::Comic)
        return;
    const QStringList paths = QFileDialog::getOpenFileNames(this, L10n::ui(QStringLiteral("选择漫画分集文件（可多选）")),
                                                            QDir::homePath(),
                                                            L10n::ui(QStringLiteral("漫画压缩包 (*.zip *.cbz)")));
    if (paths.isEmpty())
        return;
    QString root = m_settings ? m_settings->libraryRoot() : QString();
    ImportOptions opts;
    if (m_settings) {
        opts.zipEncoding = m_settings->zipEncoding();
    }
    ImportService service(*m_database, root, opts);
    QStringList msgs;
    int okCount = 0;
    for (const QString &path : paths) {
        const EpisodeAddResult r = service.addEpisodeToBook(m_bookId, path);
        msgs << r.message;
        if (r.ok)
            ++okCount;
    }
    if (okCount > 0) {
        m_files = FileDao(*m_database).listByBook(m_bookId);
        refreshFileInfo();
        refreshPreview();
        refreshEpisodePanel();
        emit bookChanged(m_bookId);
    }
    emit messageRequested(msgs.size() == 1 ? msgs.first()
                                           : L10n::ui(QStringLiteral("已添加 %1 集%2")).arg(okCount)
                                                 .arg(okCount < msgs.size() ? QStringLiteral("；") + msgs.join(QStringLiteral("；")) : QString()));
}

void BookDetailPage::importEpisodeFolder()
{
    if (!m_database || !m_book || m_book->type != BookType::Comic)
        return;
    const QString dir = QFileDialog::getExistingDirectory(this, L10n::ui(QStringLiteral("选择漫画分集文件夹")),
                                                          QDir::homePath());
    if (dir.isEmpty())
        return;
    QString root = m_settings ? m_settings->libraryRoot() : QString();
    ImportOptions opts;
    if (m_settings)
        opts.zipEncoding = m_settings->zipEncoding();
    ImportService service(*m_database, root, opts);
    const EpisodeAddResult r = service.addEpisodeToBook(m_bookId, dir);
    if (r.ok) {
        m_files = FileDao(*m_database).listByBook(m_bookId);
        refreshFileInfo();
        refreshPreview();
        refreshEpisodePanel();
        emit bookChanged(m_bookId);
    }
    emit messageRequested(r.message);
}

void BookDetailPage::detachEpisode(qint64 fileId)
{
    if (!m_database || !m_book)
        return;
    QString root = m_settings ? m_settings->libraryRoot() : QString();
    ImportService service(*m_database, root, ImportOptions());
    qint64 newBookId = 0;
    QString msg, error;
    if (!service.detachEpisode(m_bookId, fileId, &newBookId, &msg, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("移出分集失败：%1")).arg(error));
        return;
    }
    m_files = FileDao(*m_database).listByBook(m_bookId);
    refreshFileInfo();
    refreshPreview();
    refreshEpisodePanel();
    emit bookChanged(m_bookId);
    emit messageRequested(msg);
}

void BookDetailPage::showExportMenu()
{
    if (!m_book || m_files.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("这本书没有可导出的文件记录")));
        return;
    }
    QMenu menu(this);
    Theme::polishMenu(&menu);
    QAction *directAct = menu.addAction(L10n::ui(QStringLiteral("直接导出（原文件原样复制）…")));
    QAction *defaultAct = menu.addAction(m_book->type == BookType::Novel
                                             ? L10n::ui(QStringLiteral("默认导出（UTF-8 文本 TXT）…"))
                                             : L10n::ui(QStringLiteral("默认导出（CBZ 漫画包）…")));
    QAction *picked = menu.exec(m_exportBtn->mapToGlobal(QPoint(0, m_exportBtn->height() + 4)));
    if (!picked)
        return;

    QString title = m_book->title.trimmed();
    if (title.isEmpty())
        title = L10n::ui(QStringLiteral("未命名"));
    static const QString bad = QStringLiteral("\\/:*?\"<>|\r\n\t");
    for (QChar &c : title) {
        if (bad.contains(c) || c.unicode() < 0x20)
            c = QLatin1Char('_');
    }

    ExportService service;
    ExportService::Result res;
    if (picked == directAct) {
        const QString dir = QFileDialog::getExistingDirectory(this, L10n::ui(QStringLiteral("选择直接导出的目标文件夹")),
                                                              QDir::homePath());
        if (dir.isEmpty())
            return;
        res = service.exportBook(*m_book, m_files, ExportService::Mode::Direct, dir);
    } else {
        const QString suffix = m_book->type == BookType::Novel ? QStringLiteral(".txt") : QStringLiteral(".cbz");
        const QString filter = m_book->type == BookType::Novel
                ? L10n::ui(QStringLiteral("文本文件 (*.txt)")) : L10n::ui(QStringLiteral("CBZ 漫画包 (*.cbz)"));
        QString path = QFileDialog::getSaveFileName(this, L10n::ui(QStringLiteral("选择默认导出的保存位置")),
                                                    QDir::homePath() + QLatin1Char('/') + title + suffix, filter);
        if (path.isEmpty())
            return;
        if (!path.endsWith(suffix, Qt::CaseInsensitive))
            path += suffix;
        res = service.exportBook(*m_book, m_files, ExportService::Mode::Default, path);
    }
    emit messageRequested(res.message);
}

bool BookDetailPage::eventFilter(QObject *watched, QEvent *event)
{
    // 卡片纵向滚动区 / 封面横向滚动区：沿父链向上找最近的滚动区（不在整棵分集面板里 findChild）：
    // 重建分集面板销毁旧卡片时派发的 ChildRemoved / Destroy 等事件若进入查找会递归半个已析构的
    // 对象树导致栈溢出，所以只处理指针交互事件并直接跳过销毁事件。
    QScrollArea *coverScroll = nullptr;
    QScrollArea *cardScroll = nullptr;
    const QEvent::Type eventType = event->type();
    const bool coverPointerEvent = eventType == QEvent::Wheel || eventType == QEvent::MouseButtonPress
            || eventType == QEvent::MouseMove || eventType == QEvent::MouseButtonRelease;
    if (watched && coverPointerEvent) {
        auto noteScroll = [&](QScrollArea *sa) {
            if (!sa)
                return;
            if (sa->objectName() == QLatin1String("EpisodeCoverScroll"))
                coverScroll = sa;
            else if (sa->objectName() == QLatin1String("EpisodeCardScroll"))
                cardScroll = sa;
        };
        noteScroll(qobject_cast<QScrollArea *>(watched));
        for (QWidget *p = qobject_cast<QWidget *>(watched)
                     ? qobject_cast<QWidget *>(watched)->parentWidget() : nullptr;
             p && !coverScroll && !cardScroll; p = p->parentWidget()) {
            if (auto *sa = qobject_cast<QScrollArea *>(p))
                noteScroll(sa);
        }
    }
    // 卡片网格：纵向滚动；滚到卡片区尽头后把剩余滚动量交给外层简介页，滚动衔接连续。
    if (cardScroll && eventType == QEvent::Wheel && cardScroll->verticalScrollBar()) {
        QScrollBar *bar = cardScroll->verticalScrollBar();
        if (bar->maximum() > 0) {
            auto *we = static_cast<QWheelEvent *>(event);
            int dy = we->angleDelta().y();
            if (dy == 0)
                dy = we->pixelDelta().y();
            if (dy != 0) {
                const int old = bar->value();
                const int next = qBound(0, old - dy, bar->maximum());
                if (next != old) {
                    bar->setValue(next);
                    we->accept();
                    return true;
                }
                QScrollBar *outer = verticalScrollBar();
                if (outer && outer->maximum() > 0) {
                    const int outerOld = outer->value();
                    const int outerNext = qBound(0, outerOld - dy, outer->maximum());
                    if (outerNext != outerOld) {
                        outer->setValue(outerNext);
                        we->accept();
                        return true;
                    }
                }
            }
        }
    }
    if (coverScroll && coverScroll->horizontalScrollBar()) {
        QScrollBar *bar = coverScroll->horizontalScrollBar();
        if (event->type() == QEvent::Wheel && bar->maximum() > 0) {
            auto *we = static_cast<QWheelEvent *>(event);
            const QPoint d = we->angleDelta();
            const int delta = qAbs(d.x()) > qAbs(d.y()) ? -d.x() : -d.y();
            if (delta != 0) {
                const int old = bar->value();
                bar->setValue(old + delta);
                if (bar->value() != old || qAbs(delta) > 0) {
                    we->accept();
                    return true;
                }
            }
        } else if (event->type() == QEvent::MouseButtonPress && bar->maximum() > 0) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                m_coverDragging = false;
                m_coverDragStart = me->position().toPoint();
                m_coverDragStartValue = bar->value();
            }
        } else if (event->type() == QEvent::MouseMove && bar->maximum() > 0) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->buttons() & Qt::LeftButton) {
                const QPoint cur = me->position().toPoint();
                const int dx = cur.x() - m_coverDragStart.x();
                if (m_coverDragging || qAbs(dx) > 5) {
                    if (!m_coverDragging) {
                        m_coverDragging = true;
                        coverScroll->viewport()->setCursor(Qt::ClosedHandCursor);
                    }
                    bar->setValue(m_coverDragStartValue - dx);
                    me->accept();
                    return true;
                }
            }
        } else if (event->type() == QEvent::MouseButtonRelease && m_coverDragging) {
            m_coverDragging = false;
            coverScroll->viewport()->unsetCursor();
            return true;
        }
    }
    // 分集排列 / 展示按钮 hover 时整张卡片一起重绘：
    // 透明窗口下按钮单独重绘会在右侧留下 1px 竖线残留，整卡重绘最稳
    if (watched && watched->objectName() == QLatin1String("EpisodeViewBtn")
            && (event->type() == QEvent::Enter || event->type() == QEvent::Leave)) {
        if (m_episodePanel)
            m_episodePanel->update();
    }
    const int index = m_starButtons.indexOf(qobject_cast<QToolButton *>(watched));
    if (index >= 0) {
        if (event->type() == QEvent::Enter) {
            m_hoverStar = index + 1;
            refreshStars();
        } else if (event->type() == QEvent::Leave) {
            if (m_hoverStar != 0) {
                m_hoverStar = 0;
                refreshStars();
            }
        }
    } else if (watched && watched->property("episodeFileId").isValid()
               && event->type() == QEvent::MouseButtonDblClick) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton && m_bookId > 0) {
            emit readEpisodeRequested(m_bookId, watched->property("episodeFileId").toLongLong());
            return true;
        }
    } else if (watched && watched->objectName() == QLatin1String("PreviewTile")
               && event->type() == QEvent::MouseButtonRelease) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton && m_bookId > 0) {
            if (m_files.size() > 1 && m_selectedEpisodeFileId > 0)
                emit readEpisodeRequested(m_bookId, m_selectedEpisodeFileId);
            else
                emit readRequested(m_bookId);
            return true;
        }
    } else if (watched && watched->objectName() == QLatin1String("CoverPickTile")
               && event->type() == QEvent::MouseButtonRelease) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const int page = watched->property("coverPickPage").toInt();
            if (page > 0)
                pickCoverFromPage(page);
            return true;
        }
    } else if (watched == m_favoriteState && event->type() == QEvent::Resize) {
        // 评分文字变长 / 变短时，把新旧两条边界一起在卡片上重刷，盖掉透明窗口残留的 1px 透底竖线
        auto *re = static_cast<QResizeEvent *>(event);
        if (QWidget *hero = m_favoriteState->parentWidget()) {
            const QRect oldRect(m_favoriteState->pos(), re->oldSize());
            hero->update(oldRect.united(m_favoriteState->geometry()).adjusted(-2, -2, 4, 2));
        }
    }
    return QScrollArea::eventFilter(watched, event);
}
