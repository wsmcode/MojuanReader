#include "ShelfPage.h"

#include "../CoverPlaceholder.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/OrganizationDao.h"
#include "data/ReadingDao.h"
#include "app/AppSettings.h"

#include <QApplication>
#include <QBoxLayout>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QEasingCurve>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHash>
#include <QInputDialog>
#include <QPropertyAnimation>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSqlQuery>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

void makeMouseTransparent(QWidget *w);

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kMaxContentWidth = 1120;
constexpr int kGridColumns = 4;
constexpr int kSidebarWidth = 188;
constexpr int kSidebarCollapsedWidth = 46;
constexpr const char *kSidebarDockMime = "application/x-mojuan-shelf-dock";

/** 侧栏拖动柄：悬停淡驼色底，按住拖动超过系统阈值后触发 onDrag（不依赖 Q_OBJECT） */
class SidebarDragHandle : public QLabel
{
public:
    explicit SidebarDragHandle(QWidget *parent = nullptr)
        : QLabel(QStringLiteral("⠿"), parent)
    {
        setFixedSize(22, 22);
        setAlignment(Qt::AlignCenter);
        setCursor(Qt::OpenHandCursor);
        setToolTip(QStringLiteral("按住拖到左侧或右侧"));
        applyStyle(false);
    }
    std::function<void()> onDrag;

protected:
    void enterEvent(QEnterEvent *event) override
    {
        applyStyle(true);
        QLabel::enterEvent(event);
    }
    void leaveEvent(QEvent *event) override
    {
        applyStyle(m_pressed);
        QLabel::leaveEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_press = event->pos();
            m_active = true;
            m_pressed = true;
            setCursor(Qt::ClosedHandCursor);
            applyStyle(true);
            event->accept();
        } else {
            QLabel::mousePressEvent(event);
        }
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_active && (event->buttons() & Qt::LeftButton)) {
            if ((event->pos() - m_press).manhattanLength() >= QApplication::startDragDistance()) {
                m_active = false;
                if (onDrag)
                    onDrag();
            }
            event->accept();
        } else {
            QLabel::mouseMoveEvent(event);
        }
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        m_active = false;
        m_pressed = false;
        setCursor(Qt::OpenHandCursor);
        applyStyle(underMouse());
        QLabel::mouseReleaseEvent(event);
    }

private:
    void applyStyle(bool hot)
    {
        setStyleSheet(hot
            ? QStringLiteral("color: #865127; font-size: 14px; background: #f0e4d5; border-radius: 5px;")
            : QStringLiteral("color: #a39b8c; font-size: 14px; background: transparent; border-radius: 5px;"));
    }
    QPoint m_press;
    bool m_active = false;
    bool m_pressed = false;
};

/** 停靠接收区：本身透明不可见，只负责接收 QDrag 的进入 / 离开 / 松手事件 */
class SidebarDockZone : public QFrame
{
public:
    explicit SidebarDockZone(QWidget *parent = nullptr)
        : QFrame(parent)
    {
        setAcceptDrops(true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setStyleSheet(QStringLiteral("QFrame { background: transparent; border: none; }"));
    }
    std::function<void()> onEnter;
    std::function<void()> onLeave;
    std::function<void()> onDrop;

protected:
    static bool hasDockMime(const QMimeData *mime)
    {
        return mime && mime->hasFormat(QString::fromLatin1(kSidebarDockMime));
    }
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (!hasDockMime(event->mimeData())) {
            event->ignore();
            return;
        }
        event->acceptProposedAction();
        if (onEnter)
            onEnter();
    }
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (hasDockMime(event->mimeData()))
            event->acceptProposedAction();
        else
            event->ignore();
    }
    void dragLeaveEvent(QDragLeaveEvent *event) override
    {
        Q_UNUSED(event)
        if (onLeave)
            onLeave();
    }
    void dropEvent(QDropEvent *event) override
    {
        if (!hasDockMime(event->mimeData())) {
            event->ignore();
            return;
        }
        event->acceptProposedAction();
        if (onDrop)
            onDrop();
    }
};

QString paperMenuStyle()
{
    return QStringLiteral(R"QSS(
        QMenu {
            background: #fbfaf6;
            border: 1px solid #e1dcd0;
            padding: 6px;
            color: #1c1a15;
            font-family: "Microsoft YaHei UI";
            font-size: 12px;
        }
        QMenu::item { padding: 7px 26px 7px 12px; border-radius: 4px; }
        QMenu::item:selected { background: #efe6d9; }
        QMenu::item:disabled { color: #a39b8c; }
        QMenu::separator { height: 1px; background: #e9e5da; margin: 5px 8px; }
    )QSS");
}

QString typeText(BookType type)
{
    return type == BookType::Novel ? QStringLiteral("小说") : QStringLiteral("漫画");
}

QString kindText(FileKind kind)
{
    switch (kind) {
    case FileKind::Folder: return QStringLiteral("文件夹");
    case FileKind::Zip:    return QStringLiteral("ZIP");
    case FileKind::Cbz:    return QStringLiteral("CBZ");
    case FileKind::Txt:    return QStringLiteral("TXT");
    case FileKind::Epub:   return QStringLiteral("EPUB");
    default:               return QStringLiteral("文件");
    }
}

QString entryMetaText(const ShelfPage::ShelfEntry &entry)
{
    const Book &book = entry.summary.book;
    QStringList parts;
    if (book.type == BookType::Novel) {
        if (entry.summary.finished)
            parts << QStringLiteral("小说 · 已读完");
        else if (entry.summary.percent > 0.0)
            parts << QStringLiteral("小说 · 已读 %1%").arg(qRound(entry.summary.percent));
        else
            parts << QStringLiteral("小说 · 未读");
    } else {
        if (entry.pageCount > 0)
            parts << QStringLiteral("%1 · %2 页").arg(kindText(entry.fileKind)).arg(entry.pageCount);
        else
            parts << kindText(entry.fileKind);
        if (entry.summary.finished)
            parts << QStringLiteral("已读完");
        else if (entry.summary.percent > 0.0)
            parts << QStringLiteral("已读 %1%").arg(qRound(entry.summary.percent));
    }
    if (book.favoriteLevel > 0)
        parts << QStringLiteral("★ %1").arg(book.favoriteLevel);
    return parts.join(QStringLiteral(" · "));
}

/** 封面角标 / 底部细进度条（网格视图用）：叠在封面同格里，不改原封面控件 */
QWidget *makeCoverTile(const ShelfPage::ShelfEntry &entry, QWidget *parent)
{
    const Book &book = entry.summary.book;
    auto *tile = new QWidget(parent);
    tile->setAttribute(Qt::WA_TranslucentBackground, true);
    tile->setFixedHeight(232);
    auto *grid = new QGridLayout(tile);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(0);

    auto *cover = new CoverPlaceholder(book.title, tile);
    cover->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (!book.coverPath.isEmpty()) {
        const QPixmap pixmap(book.coverPath);
        if (!pixmap.isNull())
            cover->setCoverPixmap(pixmap);
    }
    makeMouseTransparent(cover);
    grid->addWidget(cover, 0, 0);

    auto *overlay = new QWidget(tile);
    overlay->setAttribute(Qt::WA_TranslucentBackground, true);
    makeMouseTransparent(overlay);
    auto *v = new QVBoxLayout(overlay);
    v->setContentsMargins(8, 8, 8, 0);
    v->setSpacing(0);
    auto *top = new QHBoxLayout;
    top->setSpacing(4);
    if (entry.summary.finished) {
        auto *done = new QLabel(QStringLiteral("已读完"), overlay);
        done->setStyleSheet(QStringLiteral(
            "background: rgba(251,250,246,0.94); color: #6d4a2a; border-radius: 8px;"
            "padding: 1px 7px; font-size: 11px; font-weight: 600;"));
        makeMouseTransparent(done);
        top->addWidget(done);
    }
    top->addStretch(1);
    if (book.favoriteLevel > 0) {
        auto *star = new QLabel(QStringLiteral("★ %1").arg(book.favoriteLevel), overlay);
        star->setStyleSheet(QStringLiteral(
            "background: rgba(251,250,246,0.94); color: #9a5f2f; border-radius: 8px;"
            "padding: 1px 7px; font-size: 11px; font-weight: 600;"));
        makeMouseTransparent(star);
        top->addWidget(star);
    }
    v->addLayout(top);
    v->addStretch(1);
    if (!entry.summary.finished && entry.summary.percent > 0.0) {
        auto *bar = new QProgressBar(overlay);
        bar->setObjectName(QStringLiteral("CoverProgress"));
        bar->setRange(0, 1000);
        bar->setValue(qBound(0, qRound(entry.summary.percent * 10.0), 1000));
        bar->setTextVisible(false);
        bar->setFixedHeight(4);
        bar->setStyleSheet(QStringLiteral(
            "QProgressBar#CoverProgress { background: rgba(28,26,21,0.22); border: none; border-radius: 2px; }"
            "QProgressBar#CoverProgress::chunk { background: #d9b98c; border-radius: 2px; }"));
        makeMouseTransparent(bar);
        v->addWidget(bar);
    }
    grid->addWidget(overlay, 0, 0);
    return tile;
}

bool pathIsUnder(const QString &path, const QString &dir)
{
    if (path.trimmed().isEmpty() || dir.trimmed().isEmpty())
        return false;
    const QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString d = QDir::cleanPath(QFileInfo(dir).absoluteFilePath()) + QLatin1Char('/');
    return p.startsWith(d, Qt::CaseInsensitive);
}

QString paperDialogStyle()
{
    return QStringLiteral(R"QSS(
        QDialog, QInputDialog { background: #fbfaf6; }
        QLabel { color: #1c1a15; font-size: 12px; }
        QLineEdit, QComboBox {
            border: 1px solid #e1dcd0; background: #fffdf8; color: #1c1a15;
            border-radius: 6px; padding: 4px 8px; font-size: 12px; min-height: 20px;
        }
        QPushButton {
            border: 1px solid #e1dcd0; background: #fbfaf6; color: #1c1a15;
            border-radius: 6px; padding: 5px 16px; font-size: 12px; min-width: 64px;
        }
        QPushButton:hover { background: #f1eee6; }
    )QSS");
}

/** 纸白风格的文本输入框；取消或空字符串返回空 */
QString promptText(QWidget *parent, const QString &title, const QString &label, bool *okOut = nullptr)
{
    QInputDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setStyleSheet(paperDialogStyle());
    dialog.setLabelText(label);
    dialog.setOkButtonText(QStringLiteral("确定"));
    dialog.setCancelButtonText(QStringLiteral("取消"));
    const bool ok = dialog.exec() == QDialog::Accepted;
    if (okOut)
        *okOut = ok;
    return ok ? dialog.textValue().trimmed() : QString();
}

/** 纸白风格的二选一/列表选择框；返回 -1 表示取消 */
int promptChoice(QWidget *parent, const QString &title, const QString &label, const QStringList &items)
{
    if (items.isEmpty())
        return -1;
    QInputDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setStyleSheet(paperDialogStyle());
    dialog.setLabelText(label);
    dialog.setComboBoxItems(items);
    dialog.setComboBoxEditable(false);
    dialog.setOkButtonText(QStringLiteral("确定"));
    dialog.setCancelButtonText(QStringLiteral("取消"));
    if (dialog.exec() != QDialog::Accepted)
        return -1;
    return items.indexOf(dialog.textValue());
}

/** 纸白风格的确认弹窗；返回用户是否点了危险操作按钮 */
bool confirmPaper(QWidget *parent, const QString &title, const QString &text,
                  const QString &informative, const QString &okText)
{
    QMessageBox box(parent);
    box.setWindowTitle(title);
    box.setIcon(QMessageBox::Question);
    box.setText(text);
    box.setInformativeText(informative);
    QPushButton *okBtn = box.addButton(okText, QMessageBox::DestructiveRole);
    QPushButton *cancelBtn = box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    box.setDefaultButton(cancelBtn);
    box.setStyleSheet(QStringLiteral(R"QSS(
        QMessageBox { background: #fbfaf6; }
        QMessageBox QLabel { color: #1c1a15; font-size: 12px; }
        QMessageBox QPushButton {
            border: 1px solid #e1dcd0; background: #fbfaf6; color: #1c1a15;
            border-radius: 7px; padding: 5px 16px; font-size: 12px; min-width: 64px;
        }
        QMessageBox QPushButton:hover { background: #f1eee6; }
    )QSS"));
    box.exec();
    return box.clickedButton() == okBtn;
}

/** 单行标题：自动在右侧加省略号（标题很长时不会硬截断），完整文字放到 tooltip */
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(const QString &text, QWidget *parent = nullptr)
        : QLabel(text, parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setPen(palette().color(QPalette::WindowText));
        p.setFont(font());
        const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, width());
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, shown);
    }
};

/** 可点击 / 可右键的卡片容器（网格与列表共用） */
class BookCard : public QFrame
{
    Q_OBJECT
public:
    explicit BookCard(qint64 bookId, QWidget *parent = nullptr)
        : QFrame(parent), m_bookId(bookId)
    {
        setObjectName(QStringLiteral("ShelfCard"));
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::PointingHandCursor);
    }

signals:
    void activated(qint64 bookId);
    void menuRequested(qint64 bookId, const QPoint &globalPos);

protected:
    void enterEvent(QEnterEvent *event) override
    {
        m_hovered = true;
        update();
        // 顶层是分层透明窗口，高 DPI 下卡片边缘的局部重绘可能漏 1px 透明缝；
        // 让父容器一起重画（父容器铺不透明纸白）就能补上。
        if (QWidget *p = parentWidget())
            p->update();
        QFrame::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hovered = false;
        update();
        if (QWidget *p = parentWidget())
            p->update();
        QFrame::leaveEvent(event);
    }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        // 照片/文字下面的纸白底必须自己铺满：顶层窗口是分层透明窗口，
        // 子控件留透明洞时局部重绘会把桌面漏出来（悬停时卡片右缘会出现 1px 黑线）。
        QPainter p(this);
        p.fillRect(rect(), Theme::kPaper);
        if (!m_hovered)
            return;
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(28, 26, 21, 10));
        p.drawRoundedRect(rect(), 8, 8);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            emit activated(m_bookId);
        QFrame::mouseReleaseEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        emit menuRequested(m_bookId, event->globalPos());
        event->accept();
    }

private:
    qint64 m_bookId = 0;
    bool m_hovered = false;
};

void makeMouseTransparent(QWidget *w)
{
    w->setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

} // namespace

ShelfPage::ShelfPage(Database *database, const QString &libraryRoot, AppSettings *settings, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
    , m_libraryRoot(libraryRoot)
    , m_settings(settings)
{
    if (m_settings) {
        const QString dock = m_settings->shelfSidebarDock();
        m_sidebarDock = (dock == QLatin1String("left")) ? SidebarDock::Left : SidebarDock::Right;
        m_sidebarCollapsedFlag = m_settings->shelfSidebarCollapsed();
    }
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 只让视口本身透明；裸 background 规则会级联到所有子控件，把主按钮 / 角标背景色盖掉
    viewport()->setObjectName(QStringLiteral("PageViewport"));
    viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));

    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);
    m_canvas = canvas;

    // 外层：左右弹簧 + 限宽 1000 的内层容器，书架居中
    auto *outer = new QHBoxLayout(canvas);
    outer->setContentsMargins(34, kContentTop, 34, 40);
    outer->setSpacing(0);
    outer->addStretch(1);

    auto *inner = new QWidget(canvas);
    inner->setObjectName(QStringLiteral("PageCanvas"));
    inner->setMaximumWidth(kMaxContentWidth);
    inner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    outer->addWidget(inner, 1000);
    outer->addStretch(1);

    auto *lay = new QVBoxLayout(inner);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(16);

    // ---------- 页头：标题 + 动态数量 + 类型筛选胶囊 ----------
    auto *header = new QHBoxLayout;
    header->setSpacing(12);

    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    auto *title = new QLabel(QStringLiteral("书架"), inner);
    title->setObjectName(QStringLiteral("PageTitle"));
    titleCol->addWidget(title);
    m_subLabel = new QLabel(QStringLiteral("本地漫画与小说"), inner);
    m_subLabel->setObjectName(QStringLiteral("PageSub"));
    titleCol->addWidget(m_subLabel);
    header->addLayout(titleCol);
    header->addStretch(1);

    auto *chips = new QWidget(inner);
    auto *chipLay = new QHBoxLayout(chips);
    chipLay->setContentsMargins(0, 0, 0, 0);
    chipLay->setSpacing(2);
    struct ChipDef { QString label; std::optional<BookType> type; };
    const QList<ChipDef> chipDefs = {
        { QStringLiteral("全部"), std::nullopt },
        { QStringLiteral("漫画"), BookType::Comic },
        { QStringLiteral("小说"), BookType::Novel },
    };
    for (const ChipDef &def : chipDefs) {
        auto *chip = new QPushButton(def.label, chips);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setAutoExclusive(true);
        chip->setChecked(!def.type.has_value());
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        const std::optional<BookType> type = def.type;
        connect(chip, &QPushButton::clicked, this, [this, type] { setTypeFilter(type); });
        chipLay->addWidget(chip);
        m_filterChips.append(chip);
    }
    header->addWidget(chips, 0, Qt::AlignVCenter);
    lay->addLayout(header);

    // 卡片区 + 书架导航侧栏（支持左 / 右 / 下停靠，可收起成竖条）
    m_bodyLayout = new QBoxLayout(QBoxLayout::LeftToRight);
    m_bodyLayout->setSpacing(18);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);

    m_sidebar = new QFrame(inner);
    m_sidebar->setObjectName(QStringLiteral("ShelfSidebar"));
    buildSidebarShell();

    m_cardsHost = new QWidget(inner);
    m_cardsHost->setObjectName(QStringLiteral("PageCanvas"));
    m_cardsHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_cardsLayout = new QVBoxLayout(m_cardsHost);
    m_cardsLayout->setContentsMargins(0, 0, 0, 0);
    m_cardsLayout->setSpacing(0);

    lay->addLayout(m_bodyLayout);
    lay->addStretch(1);
    applySidebarDockLayout();   // 把侧栏和卡片区按保存的停靠位置塞进 m_bodyLayout

    reload();
}

const ShelfPage::ShelfEntry *ShelfPage::findEntry(qint64 bookId) const
{
    for (const ShelfEntry &e : m_entries) {
        if (e.summary.book.id == bookId)
            return &e;
    }
    return nullptr;
}

void ShelfPage::setViewMode(ViewMode mode)
{
    if (m_viewMode == mode)
        return;
    m_viewMode = mode;
    reload();
}

void ShelfPage::setTypeFilter(std::optional<BookType> type)
{
    m_typeFilter = type;
    for (int i = 0; i < m_filterChips.size(); ++i) {
        const std::optional<BookType> chipType = (i == 0) ? std::optional<BookType>()
                                                          : (i == 1 ? std::optional<BookType>(BookType::Comic)
                                                                    : std::optional<BookType>(BookType::Novel));
        m_filterChips.at(i)->setChecked(chipType == type);
    }
    reload();
}

void ShelfPage::setSortMode(ShelfQuery::Sort sort)
{
    if (m_sortMode == sort)
        return;
    m_sortMode = sort;
    reload();
}

void ShelfPage::setTagFilter(const QList<qint64> &tagIds, bool matchAll)
{
    m_tagFilter = tagIds;
    m_tagMatchAll = matchAll;
    reloadKeepingScroll();
}

void ShelfPage::toggleTagFilter(qint64 tagId)
{
    if (tagId <= 0)
        return;
    if (m_tagFilter.contains(tagId))
        m_tagFilter.removeAll(tagId);
    else
        m_tagFilter.append(tagId);
    reloadKeepingScroll();
}

void ShelfPage::clearTagFilter()
{
    if (m_tagFilter.isEmpty() && m_tagMatchAll)
        return;
    m_tagFilter.clear();
    m_tagMatchAll = true;
    reloadKeepingScroll();
}

void ShelfPage::setReadStateFilter(ShelfQuery::ReadState state)
{
    if (m_readState == state)
        return;
    m_readState = state;
    reloadKeepingScroll();
}

void ShelfPage::setCategoryFilter(qint64 categoryId)
{
    if (m_categoryFilter == categoryId)
        return;
    m_categoryFilter = categoryId;
    reloadKeepingScroll();
}

void ShelfPage::setFavoriteFolderFilter(qint64 folderId)
{
    if (m_favoriteFolderFilter == folderId)
        return;
    m_favoriteFolderFilter = folderId;
    reloadKeepingScroll();
}

void ShelfPage::setFavoriteOnlyFilter(bool only)
{
    if (m_favoriteOnly == only)
        return;
    m_favoriteOnly = only;
    reloadKeepingScroll();
}

bool ShelfPage::hasExtraFilters() const
{
    return !m_tagFilter.isEmpty() || m_readState != ShelfQuery::ReadState::Any
        || m_categoryFilter > 0 || m_favoriteFolderFilter > 0 || m_favoriteOnly
        || m_minFavoriteLevel > 0;
}

void ShelfPage::clearExtraFilters()
{
    if (!hasExtraFilters())
        return;
    m_tagFilter.clear();
    m_tagMatchAll = true;
    m_readState = ShelfQuery::ReadState::Any;
    m_categoryFilter = 0;
    m_favoriteFolderFilter = 0;
    m_favoriteOnly = false;
    m_minFavoriteLevel = 0;
    reloadKeepingScroll();
}

void ShelfPage::setSidebarDock(SidebarDock dock)
{
    if (m_sidebarDock == dock)
        return;
    m_sidebarDock = dock;
    if (m_settings) {
        m_settings->setShelfSidebarDock(dock == SidebarDock::Left ? QStringLiteral("left")
                                                                 : QStringLiteral("right"));
    }
    applySidebarDockLayout();
    refreshSidebar();
    emit contentChanged();
}

void ShelfPage::setSidebarCollapsed(bool collapsed)
{
    if (m_sidebarCollapsedFlag == collapsed)
        return;
    m_sidebarCollapsedFlag = collapsed;
    if (m_settings)
        m_settings->setShelfSidebarCollapsed(collapsed);
    applySidebarGeometry();
    refreshSidebar();
    emit contentChanged();
}

void ShelfPage::buildSidebarShell()
{
    auto *outer = new QVBoxLayout(m_sidebar);
    outer->setContentsMargins(8, 8, 8, 10);
    outer->setSpacing(4);

    // ---- 展开态：拖动柄 + 标题 + 收起按钮 + 动态内容 ----
    m_sidebarExpanded = new QWidget(m_sidebar);
    auto *el = new QVBoxLayout(m_sidebarExpanded);
    el->setContentsMargins(0, 0, 0, 0);
    el->setSpacing(4);

    auto *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(4);
    auto *handle = new SidebarDragHandle(m_sidebarExpanded);
    handle->onDrag = [this] { beginSidebarDockDrag(); };
    head->addWidget(handle);
    auto *title = new QLabel(QStringLiteral("书架导航"), m_sidebarExpanded);
    title->setStyleSheet(QStringLiteral(
        "color: #8c8578; font-size: 11px; font-weight: 600; background: transparent;"));
    head->addWidget(title);
    head->addStretch(1);
    auto *collapseBtn = new QPushButton(QStringLiteral("‹"), m_sidebarExpanded);
    collapseBtn->setObjectName(QStringLiteral("ShelfNavAdd"));
    collapseBtn->setFixedSize(22, 22);
    collapseBtn->setCursor(Qt::PointingHandCursor);
    collapseBtn->setFocusPolicy(Qt::NoFocus);
    collapseBtn->setToolTip(QStringLiteral("收起成竖条"));
    collapseBtn->setStyleSheet(QStringLiteral(
        "QPushButton#ShelfNavAdd { border: 1px solid #e1dcd0; background: #fbfaf6; color: #6b6458;"
        " border-radius: 6px; font-size: 13px; padding: 0; }"
        "QPushButton#ShelfNavAdd:hover { background: #f0e4d5; border-color: #e0c9ae; color: #865127; }"));
    connect(collapseBtn, &QPushButton::clicked, this, [this] { setSidebarCollapsed(true); });
    head->addWidget(collapseBtn);
    el->addLayout(head);

    m_sidebarContentLayout = new QBoxLayout(QBoxLayout::TopToBottom, m_sidebarExpanded);
    m_sidebarContentLayout->setContentsMargins(0, 0, 0, 0);
    m_sidebarContentLayout->setSpacing(4);
    el->addLayout(m_sidebarContentLayout, 1);

    // ---- 收起态：窄竖条 ----
    m_sidebarCollapsed = new QWidget(m_sidebar);
    m_collapsedLayout = new QBoxLayout(QBoxLayout::TopToBottom, m_sidebarCollapsed);
    m_collapsedLayout->setContentsMargins(0, 0, 0, 0);
    m_collapsedLayout->setSpacing(4);

    outer->addWidget(m_sidebarExpanded, 1);
    outer->addWidget(m_sidebarCollapsed, 1);
}

void ShelfPage::applySidebarDockLayout()
{
    if (!m_bodyLayout || !m_sidebar || !m_cardsHost)
        return;
    m_bodyLayout->removeWidget(m_sidebar);
    m_bodyLayout->removeWidget(m_cardsHost);
    while (QLayoutItem *item = m_bodyLayout->takeAt(0))
        delete item;

    m_bodyLayout->setDirection(QBoxLayout::LeftToRight);
    if (m_sidebarDock == SidebarDock::Right) {
        m_bodyLayout->addWidget(m_cardsHost, 1);
        m_bodyLayout->addWidget(m_sidebar, 0);
    } else {
        m_bodyLayout->addWidget(m_sidebar, 0);
        m_bodyLayout->addWidget(m_cardsHost, 1);
    }
    applySidebarGeometry();
    m_bodyLayout->invalidate();
    if (QWidget *parent = m_bodyLayout->parentWidget())
        parent->updateGeometry();
    viewport()->update();
}

void ShelfPage::applySidebarGeometry()
{
    if (!m_sidebar)
        return;
    m_sidebar->setMinimumHeight(0);
    m_sidebar->setMaximumHeight(QWIDGETSIZE_MAX);
    m_sidebar->setFixedWidth(m_sidebarCollapsedFlag ? kSidebarCollapsedWidth : kSidebarWidth);
    m_sidebar->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    m_sidebar->updateGeometry();
}

QRect ShelfPage::dockPreviewRect(SidebarDock dock) const
{
    QWidget *host = viewport();
    const int w = host ? host->width() : 900;
    const int h = host ? host->height() : 700;
    const int pw = qBound(160, w / 6, 200);
    const int pad = 12;
    const int x = (dock == SidebarDock::Left) ? pad : (w - pad - pw);
    return QRect(x, pad, pw, qMax(160, h - pad * 2));
}

void ShelfPage::setDockPreviewTarget(SidebarDock dock)
{
    if (!m_dockIndicator)
        return;
    m_dockPreviewTarget = dock;
    if (auto *glyph = m_dockIndicator->findChild<QLabel *>(QStringLiteral("ShelfDockGlyph")))
        glyph->setText(dock == SidebarDock::Left ? QStringLiteral("⇤") : QStringLiteral("⇥"));
    if (auto *hint = m_dockIndicator->findChild<QLabel *>(QStringLiteral("ShelfDockHint")))
        hint->setText(dock == SidebarDock::Left ? QStringLiteral("松手停靠在左侧")
                                                : QStringLiteral("松手停靠在右侧"));
    const QRect target = dockPreviewRect(dock);
    if (m_dockIndicator->geometry() == target)
        return;
    auto *anim = new QPropertyAnimation(m_dockIndicator, "geometry", this);
    anim->setDuration(160);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->setStartValue(m_dockIndicator->geometry());
    anim->setEndValue(target);
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ShelfPage::showDockZones(bool visible)
{
    if (!visible) {
        for (QWidget *zone : { m_dockLeftZone, m_dockRightZone }) {
            if (zone)
                zone->hide();
        }
        if (m_dockIndicator)
            m_dockIndicator->hide();
        return;
    }

    QWidget *host = viewport();
    if (!m_dockIndicator) {
        auto *panel = new QFrame(host);
        panel->setObjectName(QStringLiteral("ShelfDockIndicator"));
        panel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        panel->setStyleSheet(QStringLiteral(
            "QFrame#ShelfDockIndicator { background: rgba(249, 245, 236, 0.97);"
            " border: 1px solid #d8c4a6; border-radius: 14px; }"));
        auto *lay = new QVBoxLayout(panel);
        lay->setContentsMargins(14, 18, 14, 18);
        lay->setSpacing(6);
        lay->addStretch(1);
        auto *glyph = new QLabel(panel);
        glyph->setObjectName(QStringLiteral("ShelfDockGlyph"));
        glyph->setAlignment(Qt::AlignCenter);
        glyph->setStyleSheet(QStringLiteral(
            "font-size: 24px; color: #9a5f2f; background: transparent; border: none;"));
        lay->addWidget(glyph);
        auto *hint = new QLabel(panel);
        hint->setObjectName(QStringLiteral("ShelfDockHint"));
        hint->setAlignment(Qt::AlignCenter);
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral(
            "font-size: 12px; font-weight: 600; color: #6d4a2a; background: transparent; border: none;"));
        lay->addWidget(hint);
        lay->addStretch(1);
        m_dockIndicatorOpacity = new QGraphicsOpacityEffect(panel);
        m_dockIndicatorOpacity->setOpacity(0.0);
        panel->setGraphicsEffect(m_dockIndicatorOpacity);
        m_dockIndicator = panel;
    }

    m_dockPreviewTarget = m_sidebarDock;
    setDockPreviewTarget(m_dockPreviewTarget);
    m_dockIndicator->setGeometry(dockPreviewRect(m_dockPreviewTarget));
    m_dockIndicator->show();
    m_dockIndicator->raise();
    if (m_dockIndicatorOpacity) {
        m_dockIndicatorOpacity->setOpacity(0.0);
        auto *fade = new QPropertyAnimation(m_dockIndicatorOpacity, "opacity", this);
        fade->setDuration(140);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->setStartValue(0.0);
        fade->setEndValue(1.0);
        fade->start(QAbstractAnimation::DeleteWhenStopped);
    }

    auto ensureZone = [host](QWidget *&zone, const std::function<void()> &onEnter,
                             const std::function<void()> &onDrop) {
        if (!zone) {
            auto *z = new SidebarDockZone(host);
            static_cast<SidebarDockZone *>(z)->onEnter = onEnter;
            static_cast<SidebarDockZone *>(z)->onDrop = onDrop;
            zone = z;
        }
        zone->show();
        zone->raise();
    };
    ensureZone(m_dockLeftZone,
               [this] { setDockPreviewTarget(SidebarDock::Left); },
               [this] { setSidebarDock(SidebarDock::Left); });
    ensureZone(m_dockRightZone,
               [this] { setDockPreviewTarget(SidebarDock::Right); },
               [this] { setSidebarDock(SidebarDock::Right); });

    const int w = host->width();
    const int h = host->height();
    m_dockLeftZone->setGeometry(0, 0, w / 2, h);
    m_dockRightZone->setGeometry(w / 2, 0, w - w / 2, h);
    m_dockLeftZone->raise();
    m_dockRightZone->raise();
}

void ShelfPage::beginSidebarDockDrag()
{
    showDockZones(true);
    auto *mime = new QMimeData;
    mime->setData(QString::fromLatin1(kSidebarDockMime), "dock");

    QPixmap chip(148, 36);
    chip.fill(Qt::transparent);
    {
        QPainter p(&chip);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(QStringLiteral("#d9c8ae")), 1));
        p.setBrush(QColor(251, 250, 246, 246));
        p.drawRoundedRect(QRectF(0.5, 0.5, 147.0, 35.0), 9, 9);
        QFont f = font();
        f.setPixelSize(12);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(QStringLiteral("#6d4a2a")));
        p.drawText(QRect(0, 0, 148, 36), Qt::AlignCenter, QStringLiteral("⠿  书架导航"));
    }

    QDrag drag(this);
    drag.setMimeData(mime);
    drag.setPixmap(chip);
    drag.setHotSpot(QPoint(24, 18));
    drag.exec(Qt::MoveAction);
    showDockZones(false);
}

void ShelfPage::refreshCollapsedBar()
{
    if (!m_collapsedLayout || !m_sidebarCollapsed)
        return;

    std::function<void(QLayoutItem *)> clearItem = [&clearItem](QLayoutItem *item) {
        if (!item)
            return;
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        } else if (QLayout *child = item->layout()) {
            while (QLayoutItem *sub = child->takeAt(0))
                clearItem(sub);
        }
        delete item;
    };
    while (QLayoutItem *item = m_collapsedLayout->takeAt(0))
        clearItem(item);

    m_collapsedLayout->setDirection(QBoxLayout::TopToBottom);
    m_collapsedLayout->setSpacing(4);

    const QString compactStyle = QStringLiteral(
        "QPushButton#ShelfNavItem { border: none; background: transparent; color: #4a453b; font-size: 12px;"
        " text-align: center; padding: 0; border-radius: 7px; }"
        "QPushButton#ShelfNavItem:hover { background: rgba(28, 26, 21, 0.05); color: #1c1a15; }"
        "QPushButton#ShelfNavItem:checked { background: #f0e4d5; color: #865127; font-weight: 600; }");
    auto makeCompact = [this, &compactStyle](const QString &glyph, const QString &tip, bool checked,
                                             const std::function<void()> &onClick) {
        auto *btn = new QPushButton(glyph, m_sidebarCollapsed);
        btn->setObjectName(QStringLiteral("ShelfNavItem"));
        btn->setCheckable(true);
        btn->setChecked(checked);
        btn->setFixedSize(28, 28);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        btn->setStyleSheet(compactStyle);
        connect(btn, &QPushButton::clicked, this, onClick);
        return btn;
    };

    auto *top = new QWidget(m_sidebarCollapsed);
    auto *topLay = new QVBoxLayout(top);
    topLay->setContentsMargins(0, 0, 0, 0);
    topLay->setSpacing(4);
    auto *handle = new SidebarDragHandle(top);
    handle->onDrag = [this] { beginSidebarDockDrag(); };
    topLay->addWidget(handle, 0, Qt::AlignHCenter);
    auto *expand = new QPushButton(QStringLiteral("›"), top);
    expand->setObjectName(QStringLiteral("ShelfNavAdd"));
    expand->setFixedSize(22, 22);
    expand->setCursor(Qt::PointingHandCursor);
    expand->setFocusPolicy(Qt::NoFocus);
    expand->setToolTip(QStringLiteral("展开书架导航"));
    expand->setStyleSheet(QStringLiteral(
        "QPushButton#ShelfNavAdd { border: 1px solid #e1dcd0; background: #fbfaf6; color: #6b6458;"
        " border-radius: 6px; font-size: 13px; padding: 0; }"
        "QPushButton#ShelfNavAdd:hover { background: #f0e4d5; border-color: #e0c9ae; color: #865127; }"));
    connect(expand, &QPushButton::clicked, this, [this] { setSidebarCollapsed(false); });
    topLay->addWidget(expand, 0, Qt::AlignHCenter);
    m_collapsedLayout->addWidget(top, 0, Qt::AlignHCenter);

    const bool noPlace = !m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0;
    m_collapsedLayout->addWidget(makeCompact(QStringLiteral("全"), QStringLiteral("全部书籍"), noPlace && m_readState == ShelfQuery::ReadState::Any, [this] {
        m_favoriteOnly = false;
        m_favoriteFolderFilter = 0;
        m_categoryFilter = 0;
        m_readState = ShelfQuery::ReadState::Any;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(QStringLiteral("★"), QStringLiteral("只看收藏"), m_favoriteOnly && noPlace, [this] {
        m_favoriteOnly = !(m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0);
        m_favoriteFolderFilter = 0;
        m_categoryFilter = 0;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(QStringLiteral("未"), QStringLiteral("未读"), m_readState == ShelfQuery::ReadState::Unread, [this] {
        m_readState = (m_readState == ShelfQuery::ReadState::Unread) ? ShelfQuery::ReadState::Any : ShelfQuery::ReadState::Unread;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(QStringLiteral("读"), QStringLiteral("在读"), m_readState == ShelfQuery::ReadState::Reading, [this] {
        m_readState = (m_readState == ShelfQuery::ReadState::Reading) ? ShelfQuery::ReadState::Any : ShelfQuery::ReadState::Reading;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(QStringLiteral("完"), QStringLiteral("已读完"), m_readState == ShelfQuery::ReadState::Finished, [this] {
        m_readState = (m_readState == ShelfQuery::ReadState::Finished) ? ShelfQuery::ReadState::Any : ShelfQuery::ReadState::Finished;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addStretch(1);
}

void ShelfPage::refreshSidebar()
{
    if (!m_sidebar || !m_sidebarContentLayout || !m_collapsedLayout || !m_sidebarExpanded || !m_sidebarCollapsed)
        return;

    m_sidebarExpanded->setVisible(!m_sidebarCollapsedFlag);
    m_sidebarCollapsed->setVisible(m_sidebarCollapsedFlag);
    if (m_sidebarCollapsedFlag) {
        refreshCollapsedBar();
        return;
    }

    std::function<void(QLayoutItem *)> clearItem = [&clearItem](QLayoutItem *item) {
        if (!item)
            return;
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        } else if (QLayout *child = item->layout()) {
            while (QLayoutItem *sub = child->takeAt(0))
                clearItem(sub);
        }
        delete item;
    };
    while (QLayoutItem *item = m_sidebarContentLayout->takeAt(0))
        clearItem(item);

    m_sidebarContentLayout->setDirection(QBoxLayout::TopToBottom);
    m_sidebarContentLayout->setSpacing(4);

    const QString itemStyle = QStringLiteral(
        "QPushButton#ShelfNavItem { border: none; background: transparent; color: #4a453b;"
        " font-size: 12px; text-align: left; padding: 0 10px; border-radius: 7px; }"
        "QPushButton#ShelfNavItem:hover { background: rgba(28, 26, 21, 0.05); color: #1c1a15; }"
        "QPushButton#ShelfNavItem:checked { background: #f0e4d5; color: #865127; font-weight: 600; }");
    auto makeItem = [&itemStyle](QWidget *parent, const QString &text, bool checked, const QString &tip) {
        auto *btn = new QPushButton(text, parent);
        btn->setObjectName(QStringLiteral("ShelfNavItem"));
        btn->setCheckable(true);
        btn->setChecked(checked);
        btn->setFixedHeight(28);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        btn->setStyleSheet(itemStyle);
        return btn;
    };
    auto makeHLine = [this] {
        auto *line = new QFrame(m_sidebarExpanded);
        line->setObjectName(QStringLiteral("ShelfNavLine"));
        line->setFixedHeight(1);
        line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        line->setStyleSheet(QStringLiteral("QFrame#ShelfNavLine { background: #ebe6da; border: none; }"));
        return line;
    };
    auto makeSection = [](QWidget *parent) {
        auto *sec = new QWidget(parent);
        auto *lay = new QVBoxLayout(sec);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(2);
        return qMakePair(sec, lay);
    };
    auto addHeader = [this](QWidget *parent, QVBoxLayout *lay, const QString &title,
                            const QString &addTip, const std::function<void()> &onAdd) {
        auto *host = new QWidget(parent);
        auto *row = new QHBoxLayout(host);
        row->setContentsMargins(4, 2, 2, 2);
        row->setSpacing(4);
        auto *label = new QLabel(title, host);
        label->setStyleSheet(QStringLiteral(
            "color: #9a9284; font-size: 11px; font-weight: 600; background: transparent;"));
        row->addWidget(label);
        row->addStretch(1);
        if (onAdd) {
            auto *add = new QPushButton(QStringLiteral("＋"), host);
            add->setObjectName(QStringLiteral("ShelfNavAdd"));
            add->setFixedSize(22, 22);
            add->setCursor(Qt::PointingHandCursor);
            add->setFocusPolicy(Qt::NoFocus);
            add->setToolTip(addTip);
            add->setStyleSheet(QStringLiteral(
                "QPushButton#ShelfNavAdd { border: 1px solid #e1dcd0; background: #fbfaf6;"
                " color: #6b6458; border-radius: 6px; font-size: 12px; padding: 0; }"
                "QPushButton#ShelfNavAdd:hover { background: #f0e4d5; border-color: #e0c9ae; color: #865127; }"));
            connect(add, &QPushButton::clicked, this, onAdd);
            row->addWidget(add);
        }
        lay->addWidget(host);
    };

    const bool dbOpen = m_database && m_database->isOpen();
    const bool noPlaceFilter = !m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0;

    // ---- 1. 浏览 ----
    auto quick = makeSection(m_sidebarExpanded);
    addHeader(quick.first, quick.second, QStringLiteral("浏览"), QString(), nullptr);
    {
        auto *allBtn = makeItem(quick.first, QStringLiteral("全部书籍"),
                                noPlaceFilter && m_readState == ShelfQuery::ReadState::Any,
                                QStringLiteral("不按收藏夹 / 分类 / 阅读状态筛选"));
        connect(allBtn, &QPushButton::clicked, this, [this] {
            m_favoriteOnly = false;
            m_favoriteFolderFilter = 0;
            m_categoryFilter = 0;
            m_readState = ShelfQuery::ReadState::Any;
            reloadKeepingScroll();
        });
        quick.second->addWidget(allBtn);

        auto *favAll = makeItem(quick.first, QStringLiteral("★  只看收藏"), m_favoriteOnly && noPlaceFilter,
                                QStringLiteral("评分 > 0 或已加入任意收藏夹的书"));
        connect(favAll, &QPushButton::clicked, this, [this] {
            m_favoriteOnly = !(m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0);
            m_favoriteFolderFilter = 0;
            m_categoryFilter = 0;
            reloadKeepingScroll();
        });
        quick.second->addWidget(favAll);
    }

    // ---- 2. 阅读状态 ----
    auto stateSec = makeSection(m_sidebarExpanded);
    addHeader(stateSec.first, stateSec.second, QStringLiteral("阅读状态"), QString(), nullptr);
    {
        struct StateDef { QString label; ShelfQuery::ReadState state; };
        const QList<StateDef> states = {
            { QStringLiteral("未读"), ShelfQuery::ReadState::Unread },
            { QStringLiteral("在读"), ShelfQuery::ReadState::Reading },
            { QStringLiteral("已读完"), ShelfQuery::ReadState::Finished },
        };
        for (const StateDef &def : states) {
            QPushButton *btn = makeItem(stateSec.first, def.label, m_readState == def.state,
                                        QStringLiteral("按阅读状态筛选（再点一次取消）"));
            connect(btn, &QPushButton::clicked, this, [this, state = def.state] {
                m_readState = (m_readState == state) ? ShelfQuery::ReadState::Any : state;
                reloadKeepingScroll();
            });
            stateSec.second->addWidget(btn);
        }
    }

    // ---- 2.5 动态分类：按类型 / 收藏级别 / 书籍实际使用的标签自动归类 ----
    auto dynSec = makeSection(m_sidebarExpanded);
    addHeader(dynSec.first, dynSec.second, QStringLiteral("动态分类"), QString(), nullptr);
    {
        auto *comicBtn = makeItem(dynSec.first, QStringLiteral("类型 · 漫画"),
                                  m_typeFilter.has_value() && *m_typeFilter == BookType::Comic,
                                  QStringLiteral("只看漫画（再点一次取消）"));
        connect(comicBtn, &QPushButton::clicked, this, [this] {
            const bool active = m_typeFilter.has_value() && *m_typeFilter == BookType::Comic;
            setTypeFilter(active ? std::nullopt : std::optional<BookType>(BookType::Comic));
        });
        dynSec.second->addWidget(comicBtn);

        auto *novelBtn = makeItem(dynSec.first, QStringLiteral("类型 · 小说"),
                                  m_typeFilter.has_value() && *m_typeFilter == BookType::Novel,
                                  QStringLiteral("只看小说（再点一次取消）"));
        connect(novelBtn, &QPushButton::clicked, this, [this] {
            const bool active = m_typeFilter.has_value() && *m_typeFilter == BookType::Novel;
            setTypeFilter(active ? std::nullopt : std::optional<BookType>(BookType::Novel));
        });
        dynSec.second->addWidget(novelBtn);

        struct FavDef { QString label; int level; };
        const QList<FavDef> favDefs = {
            { QStringLiteral("★5 收藏"), 5 },
            { QStringLiteral("★4 以上"), 4 },
            { QStringLiteral("★3 以上"), 3 },
        };
        for (const FavDef &def : favDefs) {
            QPushButton *btn = makeItem(dynSec.first, def.label, m_minFavoriteLevel == def.level,
                                        QStringLiteral("按收藏评分自动归类（再点一次取消）"));
            connect(btn, &QPushButton::clicked, this, [this, level = def.level] {
                m_minFavoriteLevel = (m_minFavoriteLevel == level) ? 0 : level;
                reloadKeepingScroll();
            });
            dynSec.second->addWidget(btn);
        }

        if (dbOpen) {
            QSqlQuery tq(m_database->db());
            if (tq.exec(QStringLiteral(
                    "SELECT t.id, t.name, COUNT(bt.book_id) AS c FROM tags t "
                    "JOIN book_tags bt ON bt.tag_id = t.id "
                    "GROUP BY t.id, t.name ORDER BY c DESC, t.name ASC LIMIT 4"))) {
                while (tq.next()) {
                    const qint64 tid = tq.value(0).toLongLong();
                    const QString name = tq.value(1).toString();
                    QPushButton *btn = makeItem(dynSec.first, QStringLiteral("标签 · %1").arg(name),
                                                m_tagFilter.contains(tid),
                                                QStringLiteral("按标签筛选（可与其它标签组合 AND / OR）"));
                    connect(btn, &QPushButton::clicked, this, [this, tid] { toggleTagFilter(tid); });
                    dynSec.second->addWidget(btn);
                }
            }
        }
    }

    // ---- 3. 收藏夹 ----
    auto favSec = makeSection(m_sidebarExpanded);
    addHeader(favSec.first, favSec.second, QStringLiteral("收藏夹"), QStringLiteral("新建顶层收藏夹"), [this] {
        if (!m_database || !m_database->isOpen())
            return;
        bool ok = false;
        const QString name = promptText(this, QStringLiteral("新建收藏夹"), QStringLiteral("收藏夹名称："), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        QString error;
        const qint64 id = OrganizationDao(*m_database).createFavoriteFolder(name.trimmed(), 0, 0, &error);
        if (id <= 0) {
            emit messageRequested(QStringLiteral("新建收藏夹失败：%1").arg(error));
            return;
        }
        emit messageRequested(QStringLiteral("已新建收藏夹「%1」").arg(name.trimmed()));
        refreshSidebar();
    });
    if (dbOpen) {
        OrganizationDao org(*m_database);
        const QList<FavoriteFolder> folders = org.listFavoriteFolders();
        if (folders.isEmpty()) {
            auto *hint = new QLabel(QStringLiteral("还没有收藏夹，点右上角 ＋ 新建"), favSec.first);
            hint->setWordWrap(true);
            hint->setStyleSheet(QStringLiteral(
                "color: #a39b8c; font-size: 11px; padding: 4px 6px; background: transparent;"));
            favSec.second->addWidget(hint);
        } else {
            std::function<void(qint64, int)> addFolderTree = [&](qint64 parentId, int depth) {
                for (const FavoriteFolder &f : folders) {
                    if (f.parentId != parentId)
                        continue;
                    QPushButton *btn = makeItem(favSec.first, QString(depth * 2, QChar(0x3000)) + f.name,
                                                m_favoriteFolderFilter == f.id,
                                                QStringLiteral("左键筛选该收藏夹；右键可新建子收藏夹或删除"));
                    connect(btn, &QPushButton::clicked, this, [this, id = f.id] {
                        m_favoriteFolderFilter = (m_favoriteFolderFilter == id) ? 0 : id;
                        m_favoriteOnly = false;
                        m_categoryFilter = 0;
                        reloadKeepingScroll();
                    });
                    btn->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(btn, &QWidget::customContextMenuRequested, this, [this, f, btn](const QPoint &pos) {
                        if (!m_database || !m_database->isOpen())
                            return;
                        QMenu menu(this);
                        Theme::polishMenu(&menu);
                        QAction *newSub = menu.addAction(QStringLiteral("新建子收藏夹…"));
                        QAction *del = menu.addAction(QStringLiteral("删除收藏夹…"));
                        QAction *chosen = menu.exec(btn->mapToGlobal(pos));
                        OrganizationDao dao(*m_database);
                        if (chosen == newSub) {
                            bool ok = false;
                            const QString name = promptText(this, QStringLiteral("新建子收藏夹"),
                                                            QStringLiteral("在「%1」下新建子收藏夹：").arg(f.name), &ok);
                            if (!ok || name.trimmed().isEmpty())
                                return;
                            QString error;
                            if (dao.createFavoriteFolder(name.trimmed(), f.id, 0, &error) <= 0) {
                                emit messageRequested(QStringLiteral("新建子收藏夹失败：%1").arg(error));
                                return;
                            }
                            emit messageRequested(QStringLiteral("已新建子收藏夹「%1」").arg(name.trimmed()));
                            refreshSidebar();
                        } else if (chosen == del) {
                            if (!confirmPaper(this, QStringLiteral("删除收藏夹"),
                                              QStringLiteral("要删除收藏夹「%1」吗？").arg(f.name),
                                              QStringLiteral("收藏夹里的书不会被删除，只是不再属于这个收藏夹；子收藏夹会一起删除。"),
                                              QStringLiteral("删除")))
                                return;
                            QString error;
                            if (!dao.deleteFavoriteFolder(f.id, &error)) {
                                emit messageRequested(QStringLiteral("删除收藏夹失败：%1").arg(error));
                                return;
                            }
                            if (m_favoriteFolderFilter == f.id)
                                m_favoriteFolderFilter = 0;
                            emit messageRequested(QStringLiteral("已删除收藏夹「%1」").arg(f.name));
                            reloadKeepingScroll();
                        }
                    });
                    favSec.second->addWidget(btn);
                    addFolderTree(f.id, depth + 1);
                }
            };
            addFolderTree(0, 0);
        }
    }

    // ---- 4. 手动分类 ----
    auto catSec = makeSection(m_sidebarExpanded);
    addHeader(catSec.first, catSec.second, QStringLiteral("手动分类"), QStringLiteral("新建顶层分类"), [this] {
        if (!m_database || !m_database->isOpen())
            return;
        bool ok = false;
        const QString name = promptText(this, QStringLiteral("新建分类"), QStringLiteral("分类名称："), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        QString error;
        const qint64 id = OrganizationDao(*m_database).createCategory(name.trimmed(), 0, 0, &error);
        if (id <= 0) {
            emit messageRequested(QStringLiteral("新建分类失败：%1").arg(error));
            return;
        }
        emit messageRequested(QStringLiteral("已新建分类「%1」").arg(name.trimmed()));
        refreshSidebar();
    });
    if (dbOpen) {
        OrganizationDao org(*m_database);
        const QList<Category> cats = org.listCategories();
        if (cats.isEmpty()) {
            auto *hint = new QLabel(QStringLiteral("还没有分类，点右上角 ＋ 新建"), catSec.first);
            hint->setWordWrap(true);
            hint->setStyleSheet(QStringLiteral(
                "color: #a39b8c; font-size: 11px; padding: 4px 6px; background: transparent;"));
            catSec.second->addWidget(hint);
        } else {
            std::function<void(qint64, int)> addCatTree = [&](qint64 parentId, int depth) {
                for (const Category &c : cats) {
                    if (c.parentId != parentId)
                        continue;
                    QPushButton *btn = makeItem(catSec.first, QString(depth * 2, QChar(0x3000)) + c.name,
                                                m_categoryFilter == c.id,
                                                QStringLiteral("左键筛选该分类；右键可新建子分类或删除"));
                    connect(btn, &QPushButton::clicked, this, [this, id = c.id] {
                        m_categoryFilter = (m_categoryFilter == id) ? 0 : id;
                        m_favoriteOnly = false;
                        m_favoriteFolderFilter = 0;
                        reloadKeepingScroll();
                    });
                    btn->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(btn, &QWidget::customContextMenuRequested, this, [this, c, btn](const QPoint &pos) {
                        if (!m_database || !m_database->isOpen())
                            return;
                        QMenu menu(this);
                        Theme::polishMenu(&menu);
                        QAction *newSub = menu.addAction(QStringLiteral("新建子分类…"));
                        QAction *del = menu.addAction(QStringLiteral("删除分类…"));
                        QAction *chosen = menu.exec(btn->mapToGlobal(pos));
                        OrganizationDao dao(*m_database);
                        if (chosen == newSub) {
                            bool ok = false;
                            const QString name = promptText(this, QStringLiteral("新建子分类"),
                                                            QStringLiteral("在「%1」下新建子分类：").arg(c.name), &ok);
                            if (!ok || name.trimmed().isEmpty())
                                return;
                            QString error;
                            if (dao.createCategory(name.trimmed(), c.id, 0, &error) <= 0) {
                                emit messageRequested(QStringLiteral("新建子分类失败：%1").arg(error));
                                return;
                            }
                            emit messageRequested(QStringLiteral("已新建子分类「%1」").arg(name.trimmed()));
                            refreshSidebar();
                        } else if (chosen == del) {
                            if (!confirmPaper(this, QStringLiteral("删除分类"),
                                              QStringLiteral("要删除分类「%1」吗？").arg(c.name),
                                              QStringLiteral("分类里的书不会被删除，只是不再属于这个分类；子分类会一起删除。"),
                                              QStringLiteral("删除")))
                                return;
                            QString error;
                            if (!dao.deleteCategory(c.id, &error)) {
                                emit messageRequested(QStringLiteral("删除分类失败：%1").arg(error));
                                return;
                            }
                            if (m_categoryFilter == c.id)
                                m_categoryFilter = 0;
                            emit messageRequested(QStringLiteral("已删除分类「%1」").arg(c.name));
                            reloadKeepingScroll();
                        }
                    });
                    catSec.second->addWidget(btn);
                    addCatTree(c.id, depth + 1);
                }
            };
            addCatTree(0, 0);
        }
    }

    // ---- 组装（竖向） ----
    m_sidebarContentLayout->addWidget(quick.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(stateSec.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(dynSec.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(favSec.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(catSec.first);
    m_sidebarContentLayout->addStretch(1);
}

void ShelfPage::setSearchText(const QString &text)
{
    if (m_searchText == text)
        return;
    m_searchText = text;
    reload();
}

QList<ShelfPage::ShelfEntry> ShelfPage::queryEntries(QString *error) const
{
    QList<ShelfEntry> entries;
    if (!m_database || !m_database->isOpen()) {
        if (error)
            *error = QStringLiteral("书库数据库未打开");
        return entries;
    }

    ShelfQuery query;
    query.type = m_typeFilter;
    query.search = m_searchText;
    query.sort = m_sortMode;
    query.tagIds = m_tagFilter;
    query.tagMatchAll = m_tagMatchAll;
    query.readState = m_readState;
    query.categoryId = m_categoryFilter;
    query.favoriteFolderId = m_favoriteFolderFilter;
    query.favoriteOnly = m_favoriteOnly;
    query.minFavoriteLevel = m_minFavoriteLevel;
    const QList<BookSummary> list = BookDao(*m_database).list(query, error);
    if (error && !error->isEmpty())
        return entries;

    ChapterDao chapterDao(*m_database);
    FileDao fileDao(*m_database);
    for (const BookSummary &summary : list) {
        ShelfEntry e;
        e.summary = summary;
        const QList<Chapter> chapters = chapterDao.listByBook(summary.book.id);
        if (!chapters.isEmpty())
            e.pageCount = chapters.first().wordCount;
        const QList<BookFile> files = fileDao.listByBook(summary.book.id);
        if (!files.isEmpty()) {
            e.fileKind = files.first().kind;
            e.filePath = files.first().path;
        }
        entries.append(e);
    }
    return entries;
}

QWidget *ShelfPage::makeCover(const ShelfEntry &entry, QWidget *parent, const QSize &size) const
{
    auto *cover = new CoverPlaceholder(entry.summary.book.title, parent);
    cover->setFixedSize(size);
    const QString coverPath = entry.summary.book.coverPath;
    if (!coverPath.isEmpty()) {
        const QPixmap pixmap(coverPath);
        if (!pixmap.isNull())
            cover->setCoverPixmap(pixmap);
    }
    makeMouseTransparent(cover);
    return cover;
}

void ShelfPage::reload()
{
    if (!m_cardsHost || !m_cardsLayout || !m_subLabel)
        return;

    refreshSidebar();

    // 先清掉旧卡片（hide + deleteLater，避免在旧卡片发出的信号里立刻析构导致悬空）
    while (QLayoutItem *item = m_cardsLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    m_entries.clear();

    if (!m_database || !m_database->isOpen()) {
        m_subLabel->setText(QStringLiteral("书库未打开"));
        m_cardsLayout->addWidget(buildEmptyState(0, true, QStringLiteral("书库数据库未打开，无法读取书架"), m_cardsHost));
        emit contentChanged();
        return;
    }

    // 书库总数（不带筛选条件），用于副标题展示
    ShelfQuery allQuery;
    ShelfQuery comicQuery;
    comicQuery.type = BookType::Comic;
    QString countError;
    const int total = BookDao(*m_database).count(allQuery, &countError);
    const int comics = countError.isEmpty() ? BookDao(*m_database).count(comicQuery, nullptr) : 0;
    const int novels = qMax(0, total - comics);
    if (total < 0) {
        m_subLabel->setText(QStringLiteral("读取书库失败"));
        m_cardsLayout->addWidget(buildEmptyState(0, true, countError, m_cardsHost));
        emit contentChanged();
        return;
    }
    if (hasExtraFilters()) {
        m_subLabel->setText(QStringLiteral("本地漫画与小说 · 共 %1 本（漫画 %2 · 小说 %3） · 已筛选")
                                    .arg(total).arg(comics).arg(novels));
    } else {
        m_subLabel->setText(QStringLiteral("本地漫画与小说 · 共 %1 本（漫画 %2 · 小说 %3）")
                                    .arg(total).arg(comics).arg(novels));
    }

    QString queryError;
    m_entries = queryEntries(&queryError);
    if (!queryError.isEmpty()) {
        m_cardsLayout->addWidget(buildEmptyState(total, true, queryError, m_cardsHost));
        emit contentChanged();
        return;
    }

    if (m_entries.isEmpty()) {
        m_cardsLayout->addWidget(buildEmptyState(total, false, QString(), m_cardsHost));
        emit contentChanged();
        return;
    }

    QWidget *cards = m_viewMode == ViewMode::Grid ? buildGrid(m_entries, m_cardsHost)
                                                  : buildList(m_entries, m_cardsHost);
    m_cardsLayout->addWidget(cards);
    m_cardsLayout->activate();
    viewport()->update();
    emit contentChanged();
}

QWidget *ShelfPage::buildGrid(const QList<ShelfEntry> &entries, QWidget *parent)
{
    auto *host = new QWidget(parent);
    host->setObjectName(QStringLiteral("PageCanvas"));
    host->setAttribute(Qt::WA_StyledBackground, true);
    auto *grid = new QGridLayout(host);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(22);
    for (int c = 0; c < kGridColumns; ++c)
        grid->setColumnStretch(c, 1);

    for (int i = 0; i < entries.size(); ++i) {
        const ShelfEntry &entry = entries.at(i);
        const Book &book = entry.summary.book;

        auto *card = new BookCard(book.id, host);
        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(6, 6, 6, 8);
        cl->setSpacing(8);

        cl->addWidget(makeCoverTile(entry, card));

        auto *titleRow = new QHBoxLayout;
        titleRow->setSpacing(6);
        auto *title = new ElidedLabel(book.title, card);
        title->setObjectName(QStringLiteral("ShelfTitle"));
        title->setToolTip(book.title);
        makeMouseTransparent(title);
        titleRow->addWidget(title, 1);

        auto *badge = new QLabel(typeText(book.type), card);
        badge->setObjectName(book.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                           : QStringLiteral("TypeBadgeMuted"));
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedHeight(20);
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        makeMouseTransparent(badge);
        titleRow->addWidget(badge, 0, Qt::AlignVCenter);
        cl->addLayout(titleRow);

        auto *meta = new QLabel(entryMetaText(entry), card);
        meta->setObjectName(QStringLiteral("CardMeta"));
        meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        makeMouseTransparent(meta);
        cl->addWidget(meta);

        connect(card, &BookCard::activated, this, &ShelfPage::openInfo);
        connect(card, &BookCard::menuRequested, this, &ShelfPage::showCardMenu);
        grid->addWidget(card, i / kGridColumns, i % kGridColumns);
    }
    return host;
}

QWidget *ShelfPage::buildList(const QList<ShelfEntry> &entries, QWidget *parent)
{
    auto *host = new QWidget(parent);
    host->setObjectName(QStringLiteral("PageCanvas"));
    host->setAttribute(Qt::WA_StyledBackground, true);
    auto *list = new QVBoxLayout(host);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(8);

    for (const ShelfEntry &entry : entries) {
        const Book &book = entry.summary.book;

        auto *card = new BookCard(book.id, host);
        card->setFixedHeight(104);
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(12, 8, 16, 8);
        row->setSpacing(14);

        row->addWidget(makeCover(entry, card, QSize(58, 80)), 0, Qt::AlignVCenter);

        auto *col = new QVBoxLayout;
        col->setSpacing(6);
        col->addStretch(1);
        auto *title = new ElidedLabel(book.title, card);
        title->setObjectName(QStringLiteral("CardTitle"));
        title->setToolTip(book.title);
        makeMouseTransparent(title);
        col->addWidget(title);

        auto *meta = new QLabel(entryMetaText(entry), card);
        meta->setObjectName(QStringLiteral("CardMeta"));
        makeMouseTransparent(meta);
        col->addWidget(meta);

        auto *path = new ElidedLabel(entry.filePath.isEmpty() ? QStringLiteral("（文件记录缺失）")
                                                              : QDir::toNativeSeparators(entry.filePath),
                                     card);
        path->setObjectName(QStringLiteral("RowMeta"));
        path->setToolTip(entry.filePath);
        makeMouseTransparent(path);
        col->addWidget(path);
        col->addStretch(1);
        row->addLayout(col, 1);

        auto *badge = new QLabel(typeText(book.type), card);
        badge->setObjectName(book.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                           : QStringLiteral("TypeBadgeMuted"));
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedHeight(20);
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        makeMouseTransparent(badge);
        row->addWidget(badge, 0, Qt::AlignVCenter);

        connect(card, &BookCard::activated, this, &ShelfPage::openInfo);
        connect(card, &BookCard::menuRequested, this, &ShelfPage::showCardMenu);
        list->addWidget(card);
    }
    return host;
}

QWidget *ShelfPage::buildEmptyState(int totalBooks, bool failed, const QString &errorText, QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setObjectName(QStringLiteral("Card"));
    card->setMinimumHeight(250);
    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(30, 30, 30, 30);
    lay->setSpacing(10);
    lay->addStretch(1);

    QString title;
    QString hint;
    if (failed) {
        title = QStringLiteral("读取书库失败");
        hint = errorText;
    } else if (totalBooks == 0) {
        title = QStringLiteral("书架还是空的");
        hint = QStringLiteral("点击右上角「导入」，选择 ZIP / CBZ / RAR / CBR / 7Z 漫画包、TXT 小说或漫画文件夹，也可以直接拖进窗口");
    } else {
        title = QStringLiteral("没有找到符合条件的书");
        hint = QStringLiteral("换个搜索词，或者切换「全部 / 漫画 / 小说」筛选试试");
    }

    auto *titleLabel = new QLabel(title, card);
    titleLabel->setObjectName(QStringLiteral("CardTitle"));
    titleLabel->setAlignment(Qt::AlignCenter);
    lay->addWidget(titleLabel);

    auto *hintLabel = new QLabel(hint, card);
    hintLabel->setObjectName(QStringLiteral("SectionHint"));
    hintLabel->setAlignment(Qt::AlignCenter);
    hintLabel->setWordWrap(true);
    lay->addWidget(hintLabel);

    if (!failed && totalBooks == 0) {
        auto *importBtn = new QPushButton(QStringLiteral("选择文件导入…"), card);
        importBtn->setObjectName(QStringLiteral("PrimaryBtn"));
        importBtn->setCursor(Qt::PointingHandCursor);
        importBtn->setFixedHeight(34);
        connect(importBtn, &QPushButton::clicked, this, &ShelfPage::importRequested);
        lay->addSpacing(6);
        lay->addWidget(importBtn, 0, Qt::AlignHCenter);
    }

    lay->addStretch(1);
    return card;
}

void ShelfPage::reloadKeepingScroll()
{
    const int pos = verticalScrollBar()->value();
    reload();
    // 等布局和滚动范围更新完，再把位置放回去（位置越界时 QScrollBar 会自动夹到最大值）
    QTimer::singleShot(0, this, [this, pos] { verticalScrollBar()->setValue(pos); });
}

void ShelfPage::openInfo(qint64 bookId)
{
    // 第 9 步起简介由 AppShell 切到 BookDetailPage“当前页”；ShelfPage 只负责发请求
    emit bookOpenRequested(bookId);
}

void ShelfPage::showCardMenu(qint64 bookId, const QPoint &globalPos)
{
    const ShelfEntry *entry = findEntry(bookId);
    if (!entry || !m_database || !m_database->isOpen())
        return;
    const QString bookTitle = entry->summary.book.title;
    OrganizationDao org(*m_database);

    const bool inReadingList = ReadingDao(*m_database).isInReadingList(bookId);
    QMenu menu(this);
    Theme::polishMenu(&menu);
    QAction *infoAct = menu.addAction(QStringLiteral("查看简介"));
    QAction *readAct = menu.addAction(QStringLiteral("开始阅读"));
    QAction *wantAct = menu.addAction(inReadingList ? QStringLiteral("移出待读") : QStringLiteral("加入待读"));
    QAction *revealAct = menu.addAction(QStringLiteral("在文件夹中显示"));
    menu.addSeparator();

    // 收藏夹：勾选状态 = 是否已在该收藏夹；支持顶层新建 / 子收藏夹嵌套
    const QList<FavoriteFolder> favorites = org.listFavoriteFolders();
    QMenu *favMenu = menu.addMenu(QStringLiteral("收藏夹  ›"));
    Theme::polishMenu(favMenu);
    QHash<QAction *, qint64> folderActions;
    {
        std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
            for (const FavoriteFolder &f : favorites) {
                if (f.parentId != parentId)
                    continue;
                const bool inside = org.booksInFavoriteFolder(f.id).contains(bookId);
                QAction *act = favMenu->addAction(QString(depth * 2, QChar(0x3000))
                                                  + (inside ? QStringLiteral("✓ ") : QString()) + f.name);
                act->setData(f.id);
                folderActions.insert(act, f.id);
                addTree(f.id, depth + 1);
            }
        };
        addTree(0, 0);
    }
    if (!favorites.isEmpty())
        favMenu->addSeparator();
    QAction *newFavoriteAct = favMenu->addAction(QStringLiteral("新建收藏夹…"));
    QAction *newSubFavoriteAct = favMenu->addAction(QStringLiteral("新建子收藏夹…"));

    // 手动分类：同上，支持树形嵌套
    const QList<Category> categories = org.listCategories();
    QMenu *catMenu = menu.addMenu(QStringLiteral("手动分类  ›"));
    Theme::polishMenu(catMenu);
    QHash<QAction *, qint64> categoryActions;
    {
        std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
            for (const Category &c : categories) {
                if (c.parentId != parentId)
                    continue;
                const bool inside = org.booksInCategory(c.id).contains(bookId);
                QAction *act = catMenu->addAction(QString(depth * 2, QChar(0x3000))
                                                  + (inside ? QStringLiteral("✓ ") : QString()) + c.name);
                act->setData(c.id);
                categoryActions.insert(act, c.id);
                addTree(c.id, depth + 1);
            }
        };
        addTree(0, 0);
    }
    if (!categories.isEmpty())
        catMenu->addSeparator();
    QAction *newCategoryAct = catMenu->addAction(QStringLiteral("新建分类…"));
    QAction *newSubCategoryAct = catMenu->addAction(QStringLiteral("新建子分类…"));

    menu.addSeparator();
    QAction *removeAct = menu.addAction(QStringLiteral("从书库移除…"));

    QAction *chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (chosen == infoAct) {
        openInfo(bookId);
    } else if (chosen == readAct) {
        emit readRequested(bookId);
    } else if (chosen == wantAct) {
        ReadingDao reading(*m_database);
        QString error;
        const bool ok = inReadingList ? reading.removeFromReadingList(bookId, &error)
                                      : reading.addToReadingList(bookId, &error);
        if (!ok) {
            emit messageRequested(QStringLiteral("%1失败：%2")
                                  .arg(inReadingList ? QStringLiteral("移出待读") : QStringLiteral("加入待读"), error));
            return;
        }
        emit messageRequested(inReadingList
                              ? QStringLiteral("已移出待读清单：《%1》").arg(bookTitle)
                              : QStringLiteral("已加入待读清单：《%1》").arg(bookTitle));
    } else if (chosen == revealAct) {
        revealInFolder(bookId);
    } else if (chosen == removeAct) {
        removeBookWithConfirm(bookId);
    } else if (folderActions.contains(chosen)) {
        const qint64 folderId = folderActions.value(chosen);
        const bool inside = org.booksInFavoriteFolder(folderId).contains(bookId);
        QString error;
        const bool ok = inside ? org.removeBookFromFavoriteFolder(folderId, bookId, &error)
                               : org.addBookToFavoriteFolder(folderId, bookId, &error);
        if (!ok) {
            emit messageRequested(QStringLiteral("更新收藏夹失败：%1").arg(error));
            return;
        }
        emit messageRequested(inside ? QStringLiteral("已从收藏夹移出《%1》").arg(bookTitle)
                                     : QStringLiteral("已收藏《%1》").arg(bookTitle));
        reloadKeepingScroll();
    } else if (chosen == newFavoriteAct || chosen == newSubFavoriteAct) {
        qint64 parentId = 0;
        if (chosen == newSubFavoriteAct) {
            if (favorites.isEmpty()) {
                emit messageRequested(QStringLiteral("还没有收藏夹，先新建一个顶层收藏夹"));
                return;
            }
            QStringList names;
            for (const FavoriteFolder &f : favorites)
                names << f.name;
            const int idx = promptChoice(this, QStringLiteral("新建子收藏夹"), QStringLiteral("放到哪个收藏夹下面："), names);
            if (idx < 0)
                return;
            parentId = favorites.at(idx).id;
        }
        bool ok = false;
        const QString name = promptText(this, QStringLiteral("新建收藏夹"), QStringLiteral("收藏夹名称："), &ok);
        if (!ok || name.isEmpty())
            return;
        QString error;
        const qint64 newId = org.createFavoriteFolder(name, parentId, 0, &error);
        if (newId <= 0) {
            emit messageRequested(QStringLiteral("新建收藏夹失败：%1").arg(error));
            return;
        }
        if (!org.addBookToFavoriteFolder(newId, bookId, &error)) {
            emit messageRequested(QStringLiteral("加入收藏夹失败：%1").arg(error));
            return;
        }
        emit messageRequested(QStringLiteral("已新建收藏夹「%1」并收藏《%2》").arg(name, bookTitle));
        reloadKeepingScroll();
    } else if (categoryActions.contains(chosen)) {
        const qint64 catId = categoryActions.value(chosen);
        const bool inside = org.booksInCategory(catId).contains(bookId);
        QString error;
        const bool ok = inside ? org.removeBookFromCategory(catId, bookId, &error)
                               : org.addBookToCategory(catId, bookId, &error);
        if (!ok) {
            emit messageRequested(QStringLiteral("更新分类失败：%1").arg(error));
            return;
        }
        emit messageRequested(inside ? QStringLiteral("已从分类移出《%1》").arg(bookTitle)
                                     : QStringLiteral("已把《%1》加入分类").arg(bookTitle));
        reloadKeepingScroll();
    } else if (chosen == newCategoryAct || chosen == newSubCategoryAct) {
        qint64 parentId = 0;
        if (chosen == newSubCategoryAct) {
            if (categories.isEmpty()) {
                emit messageRequested(QStringLiteral("还没有分类，先新建一个顶层分类"));
                return;
            }
            QStringList names;
            for (const Category &c : categories)
                names << c.name;
            const int idx = promptChoice(this, QStringLiteral("新建子分类"), QStringLiteral("放到哪个分类下面："), names);
            if (idx < 0)
                return;
            parentId = categories.at(idx).id;
        }
        bool ok = false;
        const QString name = promptText(this, QStringLiteral("新建分类"), QStringLiteral("分类名称："), &ok);
        if (!ok || name.isEmpty())
            return;
        QString error;
        const qint64 newId = org.createCategory(name, parentId, 0, &error);
        if (newId <= 0) {
            emit messageRequested(QStringLiteral("新建分类失败：%1").arg(error));
            return;
        }
        if (!org.addBookToCategory(newId, bookId, &error)) {
            emit messageRequested(QStringLiteral("加入分类失败：%1").arg(error));
            return;
        }
        emit messageRequested(QStringLiteral("已新建分类「%1」并加入《%2》").arg(name, bookTitle));
        reloadKeepingScroll();
    }
}

void ShelfPage::revealInFolder(qint64 bookId)
{
    if (!m_database || !m_database->isOpen())
        return;
    const QList<BookFile> files = FileDao(*m_database).listByBook(bookId);
    if (files.isEmpty())
        return;
    const QString path = QDir::cleanPath(files.first().path);
    if (!QFileInfo::exists(path)) {
        emit messageRequested(QStringLiteral("文件不存在：%1").arg(QDir::toNativeSeparators(path)));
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
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath()));
#endif
}

void ShelfPage::removeBookWithConfirm(qint64 bookId)
{
    if (!m_database || !m_database->isOpen())
        return;
    const std::optional<Book> book = BookDao(*m_database).findById(bookId);
    if (!book)
        return;

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("从书库移除"));
    box.setIcon(QMessageBox::Question);
    box.setText(QStringLiteral("要把《%1》从书库移除吗？").arg(book->title));
    box.setInformativeText(QStringLiteral("书库内保存的副本和封面会一起删除；link 方式引用的原始文件不会被删除。"));
    QPushButton *removeBtn = box.addButton(QStringLiteral("移除"), QMessageBox::DestructiveRole);
    QPushButton *cancelBtn = box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    box.setDefaultButton(cancelBtn);
    box.setStyleSheet(QStringLiteral(R"QSS(
        QMessageBox { background: #fbfaf6; }
        QMessageBox QLabel { color: #1c1a15; font-size: 12px; }
        QMessageBox QPushButton {
            border: 1px solid #e1dcd0; background: #fbfaf6; color: #1c1a15;
            border-radius: 6px; padding: 5px 16px; font-size: 12px; min-width: 64px;
        }
        QMessageBox QPushButton:hover { background: #f1eee6; }
    )QSS"));
    box.exec();
    if (box.clickedButton() != removeBtn)
        return;

    const QList<BookFile> files = FileDao(*m_database).listByBook(bookId);
    const QString coverPath = book->coverPath;

    QString error;
    if (!BookDao(*m_database).remove(bookId, &error)) {
        emit messageRequested(QStringLiteral("移除失败：%1").arg(error));
        return;
    }

    // 删除书库自己管理的副本（files/ 下）；link 引用仓库外的原文件一律不碰
    const QString filesDir = QDir(m_libraryRoot).filePath(QStringLiteral("files"));
    const QString coversDir = QDir(m_libraryRoot).filePath(QStringLiteral("covers"));
    for (const BookFile &file : files) {
        if (!pathIsUnder(file.path, filesDir))
            continue;
        const QString path = QDir::cleanPath(file.path);
        if (QFileInfo(path).isDir()) {
            QDir(path).removeRecursively();
        } else {
            QFile::remove(path);
            QDir().rmdir(QFileInfo(path).absolutePath());   // 只删除空的 files/<md5> 目录
        }
    }
    if (!coverPath.isEmpty() && pathIsUnder(coverPath, coversDir))
        QFile::remove(coverPath);

    reload();
    emit messageRequested(QStringLiteral("已从书库移除《%1》").arg(book->title));
}

#include "ShelfPage.moc"
