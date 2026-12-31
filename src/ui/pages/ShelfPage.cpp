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

#include <QContextMenuEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

void makeMouseTransparent(QWidget *w);

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kMaxContentWidth = 1000;
constexpr int kGridColumns = 5;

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

ShelfPage::ShelfPage(Database *database, const QString &libraryRoot, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
    , m_libraryRoot(libraryRoot)
{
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

    // 卡片区（reload() 时整体重建）
    m_cardsHost = new QWidget(inner);
    m_cardsHost->setObjectName(QStringLiteral("PageCanvas"));
    m_cardsLayout = new QVBoxLayout(m_cardsHost);
    m_cardsLayout->setContentsMargins(0, 0, 0, 0);
    m_cardsLayout->setSpacing(0);
    lay->addWidget(m_cardsHost);
    lay->addStretch(1);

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
        || m_categoryFilter > 0 || m_favoriteFolderFilter > 0 || m_favoriteOnly;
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
    reloadKeepingScroll();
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
    menu.setStyleSheet(paperMenuStyle());
    QAction *infoAct = menu.addAction(QStringLiteral("查看简介"));
    QAction *readAct = menu.addAction(QStringLiteral("开始阅读"));
    QAction *wantAct = menu.addAction(inReadingList ? QStringLiteral("移出待读") : QStringLiteral("加入待读"));
    QAction *revealAct = menu.addAction(QStringLiteral("在文件夹中显示"));
    menu.addSeparator();

    // 收藏夹：勾选状态 = 是否已在该收藏夹；支持顶层新建 / 子收藏夹嵌套
    const QList<FavoriteFolder> favorites = org.listFavoriteFolders();
    QMenu *favMenu = menu.addMenu(QStringLiteral("收藏夹"));
    favMenu->setStyleSheet(paperMenuStyle());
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
    QMenu *catMenu = menu.addMenu(QStringLiteral("手动分类"));
    catMenu->setStyleSheet(paperMenuStyle());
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
