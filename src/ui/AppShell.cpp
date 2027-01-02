#include "AppShell.h"

#include "ReadingWindow.h"

#include "SideBar.h"
#include "Theme.h"
#include "TitleBar.h"
#include "TopBar.h"
#include "HelpDialogs.h"
#include "ImportFolderDialog.h"
#include "PaperDialog.h"
#include "pages/BookDetailPage.h"
#include "pages/ReadingPage.h"
#include "pages/SettingsPage.h"
#include "pages/ShelfPage.h"

#include "app/AppSettings.h"
#include "data/BookDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/OrganizationDao.h"
#include "data/ReadingDao.h"
#include "import/ImportFolderAnalyzer.h"
#include "import/ImportQueue.h"
#include "import/ImportService.h"

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsDropShadowEffect>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include "L10n.h"
#include <QShortcut>
#include <QStackedWidget>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <utility>
#include <QWheelEvent>

namespace {

/** 工具栏 / 右键弹出的菜单单独套纸白主题（QMenu 是独立顶层窗口，不继承父控件样式） */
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

QString bookTypeLabel(BookType type)
{
    return type == BookType::Novel ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"));
}

QString sortToKey(ShelfQuery::Sort sort)
{
    switch (sort) {
    case ShelfQuery::Sort::CreatedDesc:  return QStringLiteral("created");
    case ShelfQuery::Sort::TitleAsc:     return QStringLiteral("title");
    case ShelfQuery::Sort::PublishedDesc:return QStringLiteral("published");
    case ShelfQuery::Sort::FavoriteDesc: return QStringLiteral("favorite");
    case ShelfQuery::Sort::LastReadDesc: return QStringLiteral("lastread");
    case ShelfQuery::Sort::ReadCountDesc:return QStringLiteral("readcount");
    case ShelfQuery::Sort::FileSizeDesc: return QStringLiteral("filesize");
    case ShelfQuery::Sort::UpdatedDesc:
    default:                             return QStringLiteral("updated");
    }
}

ShelfQuery::Sort sortFromKey(const QString &key)
{
    if (key == QLatin1String("created"))   return ShelfQuery::Sort::CreatedDesc;
    if (key == QLatin1String("title"))     return ShelfQuery::Sort::TitleAsc;
    if (key == QLatin1String("published")) return ShelfQuery::Sort::PublishedDesc;
    if (key == QLatin1String("favorite"))  return ShelfQuery::Sort::FavoriteDesc;
    if (key == QLatin1String("lastread"))  return ShelfQuery::Sort::LastReadDesc;
    if (key == QLatin1String("readcount")) return ShelfQuery::Sort::ReadCountDesc;
    if (key == QLatin1String("filesize"))  return ShelfQuery::Sort::FileSizeDesc;
    return ShelfQuery::Sort::UpdatedDesc;
}

} // namespace

AppShell::AppShell(Database *database, AppSettings *settings, const QString &libraryRoot, QWidget *parent)
    : QWidget(parent)
    , m_database(database)
    , m_settings(settings)
    , m_libraryRoot(libraryRoot)
{
    setObjectName(QStringLiteral("AppShell"));
    setAcceptDrops(true);
    applyStyle();

    // 子控件顺序：导航栏 -> 页面栈 -> 工具栏（越后越靠上） -> Toast（最上层）
    m_sideBar = new SideBar(this);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("PageStack"));
    m_reading = new ReadingPage(m_database, m_stack);
    m_shelf = new ShelfPage(m_database, m_libraryRoot, m_settings, m_stack);
    // 第 14 步：应用设置里保存的书架默认视图 / 默认排序
    if (m_settings) {
        m_shelf->setViewMode(m_settings->shelfDefaultView() == QLatin1String("list")
                                 ? ShelfPage::ViewMode::List : ShelfPage::ViewMode::Grid);
        m_shelf->setSortMode(sortFromKey(m_settings->shelfDefaultSort()));
    }
    m_settingsPage = new SettingsPage(m_settings, m_stack);
    m_detail = new BookDetailPage(m_database, m_settings, m_stack);
    m_stack->addWidget(m_reading);
    m_stack->addWidget(m_shelf);
    m_stack->addWidget(m_settingsPage);
    m_stack->addWidget(m_detail);

    m_topBar = new TopBar(this);

    m_toast = new QLabel(this);
    m_toast->setObjectName(QStringLiteral("Toast"));
    m_toast->setAlignment(Qt::AlignCenter);
    m_toast->setTextFormat(Qt::RichText);
    m_toast->setWordWrap(true);
    m_toast->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_toast->setMaximumWidth(480);
    auto *toastShadow = new QGraphicsDropShadowEffect(m_toast);
    toastShadow->setBlurRadius(28);
    toastShadow->setOffset(0, 6);
    toastShadow->setColor(QColor(24, 20, 14, 92));
    m_toast->setGraphicsEffect(toastShadow);
    m_toast->hide();
    m_toastTimer = new QTimer(this);
    m_toastTimer->setSingleShot(true);
    connect(m_toastTimer, &QTimer::timeout, m_toast, &QLabel::hide);

    connect(m_sideBar, &SideBar::pageRequested, this, &AppShell::showPage);
    connect(m_sideBar, &SideBar::menuRequested, this, &AppShell::showOverflowMenu);
    connect(m_topBar, &TopBar::toolTriggered, this, &AppShell::onToolTriggered);
    // 第 14 步 · 简繁切换快捷键：Ctrl+T 与工具栏「简繁」按钮一致，直接按一下切换，不弹菜单 / 弹窗
    auto *smartShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+T")), this);
    smartShortcut->setContext(Qt::WindowShortcut);
    connect(smartShortcut, &QShortcut::activated, this, [this] {
        if (m_currentPage != 1 || !m_shelf)
            return;
        m_shelf->toggleScriptConversion();
    });
    // 第 21 步：统一快捷键（全局 / 书架 / 简介页；阅读窗口自己的快捷键在 ReadingWindow 内处理）
    installShortcuts();
    connect(m_topBar, &TopBar::searchTextChanged, m_shelf, &ShelfPage::setSearchText);
    connect(m_reading, &ReadingPage::bookOpenRequested, this, &AppShell::showBookDetail);
    connect(m_reading, &ReadingPage::messageRequested, this, [this](const QString &text) { showToast(text); });
    connect(m_reading, &ReadingPage::shelfRequested, this, [this] { showPage(1); });
    connect(m_reading, &ReadingPage::contentChanged, this, &AppShell::contentScrolled);
    connect(m_shelf, &ShelfPage::contentChanged, this, &AppShell::contentScrolled);
    // 第 14 步：设置页改了书架默认视图 / 排序时立即生效（当前会话立刻切换）
    if (m_settings) {
        connect(m_settings, &AppSettings::changed, this, [this](const QString &key) {
            if (key == QLatin1String("shelf/defaultView")) {
                const ShelfPage::ViewMode mode = m_settings->shelfDefaultView() == QLatin1String("list")
                        ? ShelfPage::ViewMode::List : ShelfPage::ViewMode::Grid;
                if (m_shelf->viewMode() != mode)
                    m_shelf->setViewMode(mode);
                syncShelfToolState();
            } else if (key == QLatin1String("shelf/defaultSort")) {
                const ShelfQuery::Sort sort = sortFromKey(m_settings->shelfDefaultSort());
                if (m_shelf->sortMode() != sort)
                    m_shelf->setSortMode(sort);
            }
        });
    }
    connect(m_shelf, &ShelfPage::messageRequested, this, [this](const QString &text) { showToast(text); });
    connect(m_shelf, &ShelfPage::batchModeChanged, this, [this](bool) { syncShelfToolState(); });
    connect(m_shelf, &ShelfPage::importRequested, this, [this] { showImportMenu(QCursor::pos()); });
    connect(m_shelf, &ShelfPage::bookOpenRequested, this, &AppShell::showBookDetail);
    connect(m_detail, &BookDetailPage::backRequested, this, [this] { showPage(1); });
    connect(m_detail, &BookDetailPage::messageRequested, this, [this](const QString &text) { showToast(text); });
    // 简介页改了标题 / 作者 / 评分 / 标签等才把书架标记为需要重查，普通返回不重建卡片
    connect(m_detail, &BookDetailPage::bookChanged, this, [this](qint64) { m_shelfDirty = true; });
    // 第 11 步：三处入口统一走独立阅读窗口
    connect(m_reading, &ReadingPage::readRequested, this, &AppShell::openReader);
    connect(m_shelf, &ShelfPage::readRequested, this, &AppShell::openReader);
    connect(m_detail, &BookDetailPage::readRequested, this, &AppShell::openReader);
    connect(m_detail, &BookDetailPage::readEpisodeRequested, this, &AppShell::openReaderAt);

    // 页面滚动时都通知外壳刷新毛玻璃
    for (QScrollArea *page : { static_cast<QScrollArea *>(m_reading),
                               static_cast<QScrollArea *>(m_shelf),
                               static_cast<QScrollArea *>(m_settingsPage),
                               static_cast<QScrollArea *>(m_detail) }) {
        connect(page->verticalScrollBar(), &QScrollBar::valueChanged, this, &AppShell::contentScrolled);
    }

    // 右上角对齐：
    // 页面栈铺满整个右侧（从卡片最顶部开始，内容从毛玻璃下面穿过）
    // 工具栏浮在页面栈上方，顶部贴着标题栏下沿
    // 启动页按「设置 → 通用 → 启动时打开」决定：reading / shelf / last（上次停留的主页面）
    int startPage = 0;
    if (m_settings) {
        const QString sp = m_settings->startupPage();
        if (sp == QLatin1String("shelf")) {
            startPage = 1;
        } else if (sp == QLatin1String("last")) {
            const QString last = m_settings->lastPage();
            startPage = last == QLatin1String("shelf") ? 1 : last == QLatin1String("settings") ? 2 : 0;
        }
    }
    showPage(startPage);
}

AppShell::~AppShell()
{
    closeAllReaders();
}

void AppShell::refreshAppearance()
{
    Theme::refreshStyles(this);
    const auto all = findChildren<QWidget *>();
    for (QWidget *w : all) {
        if (w)
            w->update();
    }
    for (const QPointer<ReadingWindow> &reader : m_readers) {
        if (!reader)
            continue;
        Theme::refreshStyles(reader);
        reader->update();
    }
    update();
    if (m_sideBar)
        m_sideBar->update();
    if (m_topBar)
        m_topBar->update();
}

void AppShell::reloadForPrivacy()
{
    if (m_reading)
        m_reading->reloadKeepingScroll();
    if (m_shelf)
        m_shelf->reloadKeepingScroll();
}

void AppShell::closeAllReaders()
{
    const QList<QPointer<ReadingWindow>> readers = m_readers;
    for (const QPointer<ReadingWindow> &w : readers) {
        if (w)
            w->close();
    }
    m_readers.clear();
}

void AppShell::positionReaderWindow(ReadingWindow *reader)
{
    // 窗口自带 18px 自绘阴影边距，所以这里给的是「卡片尺寸 + 2*18」
    constexpr int kShadowMargin = 18;
    QScreen *scr = screen();
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    const int cardW = qBound(900, int(avail.width() * 0.72), 1240);
    const int cardH = qBound(600, int(avail.height() * 0.80), 860);

    QPoint center = avail.center();
    if (isVisible()) {
        // 注意：AppShell 是主窗口里的子控件，geometry() 是相对主窗口的坐标；
        // 这里要的是顶层主窗口在屏幕上的位置
        const QRect ag = window()->geometry();
        if (avail.intersects(ag))
            center = ag.center();
    }
    QRect r(0, 0, cardW + 2 * kShadowMargin, cardH + 2 * kShadowMargin);
    r.moveCenter(center);
    if (r.left() < avail.left())       r.moveLeft(avail.left());
    if (r.right() > avail.right())     r.moveRight(avail.right());
    if (r.top() < avail.top())         r.moveTop(avail.top());
    if (r.bottom() > avail.bottom())   r.moveBottom(avail.bottom());
    reader->setGeometry(r);
}

void AppShell::openReader(qint64 bookId)
{
    openReaderAt(bookId, -1);
}

void AppShell::openReaderAt(qint64 bookId, qint64 startFileId)
{
    if (bookId <= 0)
        return;
    if (!m_database || !m_database->isOpen()) {
        showToast(L10n::ui(QStringLiteral("无法打开阅读窗口：书库数据库未打开")), 5000);
        return;
    }
    // 文件与元数据不符只是提醒标记，不拦截阅读（文件丢失才拦）
    // 原始文件丢失：不打开空白阅读窗，提示原存储位置并引导去简介页重新对接
    const QList<BookFile> sourceFiles = FileDao(*m_database).listByBook(bookId);
    if (!sourceFiles.isEmpty()) {
        bool anyAvailable = false;
        for (const BookFile &f : sourceFiles) {
            if (ImportService::sourceExists(f)) {
                anyAvailable = true;
                break;
            }
        }
        if (!anyAvailable) {
            const QString path = QDir::toNativeSeparators(sourceFiles.first().path);
            showToast(L10n::ui(QStringLiteral("文件丢失，无法开始阅读。丢失前的存储位置：%1\n请在简介页点「重新检测」，或点「更改存储位置…」重新指向文件")).arg(path), 8000);
            return;
        }
    }
    // 同一本书已经开着：直接提到最前面
    for (const QPointer<ReadingWindow> &existing : std::as_const(m_readers)) {
        if (existing && existing->bookId() == bookId) {
            if (startFileId > 0)
                existing->jumpToFile(startFileId);
            if (existing->isMinimized())
                existing->showNormal();
            existing->raise();
            existing->activateWindow();
            return;
        }
    }
    m_readers.removeAll(QPointer<ReadingWindow>());

    // 超过同时打开数量：先关掉最早打开的（关闭时会把进度和历史写盘）
    const int maxWindows = qBound(1, m_settings ? m_settings->maxWindows() : 1, 5);
    while (!m_readers.isEmpty() && m_readers.size() >= maxWindows) {
        const QPointer<ReadingWindow> oldest = m_readers.takeFirst();
        if (oldest)
            oldest->close();
    }

    auto *reader = new ReadingWindow(m_database, m_settings);
    reader->setAttribute(Qt::WA_DeleteOnClose, true);
    positionReaderWindow(reader);        // 必须在 loadBook 之前：按舞台尺寸算卷轴 / 小说滚动位置
    QString error;
    if (startFileId > 0 ? !reader->loadBook(bookId, startFileId, &error)
                        : !reader->loadBook(bookId, &error)) {
        delete reader;
        showToast(L10n::ui(QStringLiteral("无法打开阅读窗口：%1")).arg(error), 6000);
        return;
    }
    connect(reader, &ReadingWindow::closed, this, &AppShell::onReaderClosed);
    m_readers.append(reader);
    reader->show();
    reader->raise();
    reader->activateWindow();
}

void AppShell::onReaderClosed(qint64 bookId)
{
    for (int i = m_readers.size() - 1; i >= 0; --i) {
        const QPointer<ReadingWindow> &w = m_readers.at(i);
        if (!w || w->bookId() == bookId)
            m_readers.removeAt(i);
    }
    // 阅读窗口关闭时已写盘：刷新它可能影响的页面（保留滚动位置）
    if (m_currentPage == 0)
        m_reading->reloadKeepingScroll();
    else if (m_currentPage == 1)
        m_shelf->reloadKeepingScroll();
    else
        m_shelfDirty = true;
}

void AppShell::applyStyle()
{
    // 样式集中写在这里：纸白 + 墨色 + 赭石棕，圆角统一 8px / 6px
    // 颜色写死为 Theme.h 里的同一组数值（QSS 里不能直接引用 C++ 常量，改色时两边一起改）
    Theme::setStyle(this, QStringLiteral(R"QSS(
/* ---------- 页面滚动区 ---------- */
QScrollArea#PageScroll { border: none; background: transparent; }
/* 页面画布透明：露出 FramelessWindow 按 Theme::paper() 自绘的圆角纸面，
   既让书架卡片底色与背板在纸白 / 暖纸 / 夜墨下完全一致，也避免矩形画布盖住窗口右下 / 右上圆角 */
#PageCanvas { background: transparent; }
#PageStack { background: transparent; border: none; }

/* ---------- 页面文字 ---------- */
QLabel#PageTitle    { color: #1c1a15; font-size: 24px; font-weight: 600; background: transparent; }
QLabel#PageSub      { color: #8c8578; font-size: 12px; background: transparent; }
QLabel#SectionTitle { color: #1c1a15; font-size: 14px; font-weight: 600; background: transparent; }
QLabel#SectionHint  { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#CardTitle    { color: #1c1a15; font-size: 15px; font-weight: 600; background: transparent; }
QLabel#CardMeta     { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#RowTitle     { color: #1c1a15; font-size: 12px; font-weight: 500; background: transparent; }
QLabel#RowMeta      { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#ShelfTitle   { color: #1c1a15; font-size: 13px; font-weight: 600; background: transparent; }
QLabel#DetailTitle  { color: #1c1a15; font-size: 16px; font-weight: 600; background: transparent; }

/* ---------- 简介页（第 9 步） ---------- */
QLabel#DetailHeroTitle { color: #1c1a15; font-size: 26px; font-weight: 600; background: transparent; }
QLabel#DetailMeta      { color: #6b6458; font-size: 12px; background: transparent; }
QLabel#FieldLabel      { color: #6b6458; font-size: 11px; font-weight: 600; background: transparent; }
QLabel#InfoValue       { color: #1c1a15; font-size: 12px; background: transparent; }
QLabel#PathValue       { color: #8c8578; font-size: 11px; background: transparent; }

/* ---------- 简介页：文件丢失提示条 ---------- */
QFrame#MissingCard {
    background: #f7efe2;
    border: 1px solid #e2cba9;
    border-radius: 10px;
}
QFrame#MissingCard[state="mismatch"] {
    background: #f4e3d2;
    border: 1px solid #d39a64;
}
QFrame#MissingCard[state="mismatch-meta"] {
    background: #f7f0e4;
    border: 1px solid #e2cba9;
}
QLabel#MissingBadge {
    background: #9a5f2f;
    color: #fbfaf6;
    border-radius: 11px;
    font-size: 13px;
    font-weight: 700;
}
QLabel#MissingTitle { color: #7a4a24; font-size: 13px; font-weight: 700; background: transparent; }
QLabel#MissingPath  { color: #3b2f24; font-size: 12px; font-weight: 600; background: transparent; }
QLabel#MissingHint  { color: #6b5a48; font-size: 11px; background: transparent; }
QLabel#MismatchBadge {
    background: #9a5f2f;
    color: #fbfaf6;
    border-radius: 4px;
    padding: 0 6px;
    font-size: 10px;
}
QLabel#MismatchBadgeMild {
    background: #f4e8d8;
    color: #865127;
    border: 1px solid #d8b68e;
    border-radius: 4px;
    padding: 0 6px;
    font-size: 10px;
}
QLabel#FavoriteState   { color: #8c8578; font-size: 12px; background: transparent; }
QLabel#FavoriteState[active="true"] { color: #865127; font-weight: 600; }
QLabel#AliasLine { color: #865127; font-size: 12px; background: transparent; }
QLabel#DescText {
    color: #2a2721;
    font-size: 13px;
    background: transparent;
}
QLabel#DescText[empty="true"] { color: #a39b8c; font-size: 12px; }
QLabel#GroupLabel {
    color: #6b6458;
    font-size: 11px;
    font-weight: 600;
    background: transparent;
}
QLabel#TagMessage {
    color: #865127;
    font-size: 11px;
    background: transparent;
}

QFrame#CoverFrame {
    background: transparent;
    border: none;
    border-radius: 0;
}

QLineEdit#Field, QPlainTextEdit#DescEdit {
    background: #fdfcf9;
    border: 1px solid #e1dcd0;
    border-radius: 6px;
    padding: 0 10px;
    color: #1c1a15;
    font-size: 12px;
    selection-background-color: #e6d6c2;
    selection-color: #1c1a15;
}
QLineEdit#Field:focus, QPlainTextEdit#DescEdit:focus { border: 1px solid #c2a382; }
QPlainTextEdit#DescEdit { padding: 8px 10px; }

QPushButton#GhostBtn {
    border: 1px solid #e1dcd0;
    background: #fbfaf6;
    color: #4a453b;
    border-radius: 7px;
    padding: 0 14px;
    font-size: 12px;
}
QPushButton#GhostBtn:hover { background: #f1eee6; color: #1c1a15; }
QPushButton#GhostBtn:pressed { background: #e9e4d8; }
QPushButton#GhostBtn:disabled { color: #b3ab9c; border-color: #ece8dd; background: #fbfaf6; }
QPushButton#TextLinkBtn {
    border: none;
    background: transparent;
    color: #865127;
    padding: 0 4px;
    font-size: 11px;
}
QPushButton#TextLinkBtn:hover { color: #6f4220; text-decoration: underline; }
QPushButton#TextLinkBtn:disabled { color: #c3bbac; text-decoration: none; }

/* 简介页：多封面管理 + 全本缩略图预览 */
QFrame#CoverTile {
    background: #f8f5ee;
    border: 1px solid #e4ded2;
    border-radius: 8px;
}
QFrame#CoverTile[active="true"] {
    background: #fbf4e8;
    border: 1px solid #c59a6b;
}
QLabel#CoverTileThumb {
    background: #f1eee6;
    border-radius: 5px;
    color: #a39b8c;
    font-size: 11px;
}
QLabel#CoverTileMeta { color: #6b5a48; font-size: 11px; background: transparent; }
QLabel#CoverActiveBadge {
    background: #9a5f2f;
    color: #fbfaf6;
    border-radius: 6px;
    font-size: 11px;
    font-weight: 600;
}
QPushButton#CoverTileBtn {
    border: 1px solid #e1dcd0;
    background: #fbfaf6;
    color: #4a453b;
    border-radius: 6px;
    padding: 0 6px;
    font-size: 11px;
}
QPushButton#CoverTileBtn:hover { background: #f1eee6; color: #1c1a15; }
QFrame#CoverPickTile {
    background: #f8f5ee;
    border: 1px solid #e4ded2;
    border-radius: 7px;
}
QFrame#CoverPickTile:hover {
    background: #fbf4e8;
    border: 1px solid #c59a6b;
}
QFrame#CoverPickTile[saved="true"] {
    border: 1px solid #d8b68e;
}
QLabel#CoverPickThumb {
    background: #f1eee6;
    border-radius: 4px;
    color: #a39b8c;
    font-size: 11px;
}
QLabel#CoverPickPage { color: #6b5a48; font-size: 11px; background: transparent; }
QFrame#PreviewTile {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 8px;
}
QFrame#PreviewTile:hover {
    background: #f5f0e6;
    border: 1px solid #dcc4a6;
}
QLabel#PreviewThumb {
    background: #f1eee6;
    border-radius: 5px;
    color: #a39b8c;
    font-size: 11px;
}
QLabel#PreviewPage { color: #6b6458; font-size: 11px; background: transparent; }
QWidget#PreviewHost, QWidget#CoverPanelHost, QWidget#CoverPickHost, QWidget#CoverPagePicker,
QWidget#EpisodeHost {
    background: transparent;
}
QPushButton#EpisodeViewBtn {
    border: 1px solid transparent;
    background: transparent;
    color: #8c8273;
    font-size: 11px;
    padding: 2px 8px;
    border-radius: 6px;
}
QPushButton#EpisodeViewBtn:hover { color: #5c4a36; background: #f3ece0; }
QPushButton#EpisodeViewBtn:checked { background: #f0e4d5; border-color: #e0c9ae; color: #865127; font-weight: 600; }
QPushButton#EpisodeViewBtn:focus { outline: none; }
QPushButton#EpisodeExpandBtn {
    background: #fbfaf6;
    border: 1px solid #d9cfbd;
    border-radius: 15px;
    color: #6b5a48;
    font-size: 12px;
    padding: 3px 18px;
}
QPushButton#EpisodeExpandBtn:hover { border-color: #b98b5e; color: #5a412a; background: #f7efe2; }
QPushButton#EpisodeExpandBtn:pressed { background: #efe4d3; }
QPushButton#EpisodePill {
    background: #fbf8f1;
    border: 1px solid #d9cfbd;
    border-radius: 12px;
    padding: 0;
}
QPushButton#EpisodePill:hover { border-color: #b98b5e; background: #f7efe2; }
QPushButton#EpisodePill[selected="true"] { background: #9a5f2f; border-color: #9a5f2f; }
QPushButton#EpisodePill[selected="true"]:hover { background: #9a5f2f; border-color: #9a5f2f; }
QFrame#EpisodeSelectedBar { background: transparent; border: none; }
QLabel#EpisodeBarTitle { color: #241f18; font-size: 13px; font-weight: 600; background: transparent; }
QPushButton#EpisodeBarBtn { background: #fbfaf6; border: 1px solid #d9cfbd; border-radius: 6px; color: #6b5a48; font-size: 11px; padding: 2px 9px; }
QPushButton#EpisodeBarBtn:hover { border-color: #b98b5e; color: #5a412a; background: #f7efe2; }
QPushButton#EpisodeBarBtn:disabled { color: #c3bbac; border-color: #e8e1d5; }
QFrame#EpisodeCard {
    background: #fbf9f4;
    border: 1px solid #e6dfd2;
    border-radius: 10px;
}
QFrame#EpisodeCard:hover { border-color: #cdb79d; background: #faf6ee; }
QFrame#EpisodeCard[selected="true"] { border: 2px solid #c47a2c; background: #f7ecdd; }
QLabel#EpisodeCardThumb { background: #f1ece2; border-radius: 8px; color: #9a9182; font-size: 11px; }
QLabel#EpisodeCardIndex { color: #9a5f2f; font-size: 14px; font-weight: 700; background: transparent; }
QLabel#EpisodeCardTitle { color: #241f18; font-size: 13px; font-weight: 600; background: transparent; }
QPushButton#EpisodeCardBtn {
    border: none;
    background: transparent;
    color: #7a6e5e;
    font-size: 11px;
    padding: 2px 5px;
    border-radius: 5px;
}
QPushButton#EpisodeCardBtn:hover { background: #efe6d8; color: #5c4a36; }
QPushButton#EpisodeCardBtn:disabled { color: #c7bfb0; }
QScrollArea#EpisodeCoverScroll { background: transparent; border: none; }
QFrame#EpisodeCoverCard {
    background: #f3efe6;
    border: 1px solid #e6dfd2;
    border-radius: 12px;
}
QFrame#EpisodeCoverCard:hover { border-color: #cdb79d; }
QFrame#EpisodeCoverCard[selected="true"] { background: #9a5f2f; border: 2px solid #9a5f2f; }
QLabel#EpisodeCoverThumb { background: #e9e2d5; border-radius: 8px; color: #9a9182; font-size: 11px; }
QLabel#EpisodeCoverIndex { color: #9a5f2f; font-size: 14px; font-weight: 700; background: transparent; }
QLabel#EpisodeCoverTitle { color: #241f18; font-size: 12px; font-weight: 600; background: transparent; }
QLabel#EpisodeCoverMeta { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#EpisodeCoverIndex[selected="true"] { color: #fbfaf6; }
QLabel#EpisodeCoverTitle[selected="true"] { color: #fbfaf6; }
QLabel#EpisodeCoverMeta[selected="true"] { color: #f1dfc9; }
QFrame#EpisodeList {
    background: transparent;
    border: none;
}
QFrame#EpisodeRow {
    background: transparent;
    border: none;
}
QFrame#EpisodeRow:hover { background: #f2ebdf; }
QFrame#EpisodeDivider { background: #ece5d9; border: none; }
QLabel#EpisodeIndex {
    color: #9a5f2f;
    font-size: 13px;
    font-weight: 600;
    background: transparent;
}
QLabel#EpisodeTitle {
    color: #241f18;
    font-size: 14px;
    font-weight: 500;
    background: transparent;
}
QLabel#EpisodeMeta { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#EpisodePages { color: #978e7f; font-size: 12px; background: transparent; padding-right: 4px; }
QPushButton#EpisodeActionBtn {
    border: none;
    background: transparent;
    color: #7a6e5e;
    font-size: 11px;
    padding: 2px 5px;
    border-radius: 5px;
}
QPushButton#EpisodeActionBtn:hover { background: #e7dfd1; color: #5c4a36; }
QPushButton#EpisodeActionBtn:disabled { color: #c7bfb0; }
QPushButton#EpisodeMoreBtn {
    border: none;
    background: transparent;
    color: #a89e8e;
    font-size: 16px;
    padding: 0;
    border-radius: 5px;
}
QPushButton#EpisodeMoreBtn:hover { background: #e7dfd1; color: #5c4a36; }
QPushButton#LinkBtn {
    border: none;
    background: transparent;
    color: #865127;
    font-size: 12px;
    padding: 2px 6px;
    border-radius: 5px;
}
QPushButton#LinkBtn:hover { background: #f2e9dc; }
QPushButton#PrimarySmallBtn {
    border: none;
    background: #9a5f2f;
    color: #fbfaf6;
    font-size: 12px;
    padding: 3px 10px;
    border-radius: 5px;
}
QPushButton#PrimarySmallBtn:hover { background: #865127; }
QLineEdit#EpisodeEdit {
    background: #fbfaf6;
    border: 1px solid #cfc5b4;
    border-radius: 6px;
    padding: 2px 8px;
    color: #241f18;
    font-size: 13px;
}
QLineEdit#EpisodeEdit:focus { border: 1px solid #9a5f2f; }
QPushButton#PrimaryBtn:disabled { background: #d8cdbf; color: #fbfaf6; }

QToolButton#StarBtn {
    border: none;
    background: transparent;
    color: #d8d1c4;
    font-family: "Segoe UI Symbol";
    font-size: 20px;
    padding: 0;
}
QToolButton#StarBtn[filled="true"] { color: #b07a2a; }

QPushButton#TagChip {
    border: 1px solid #e6e2d7;
    background: #f1eee6;
    color: #6b5a48;
    border-radius: 11px;
    padding: 0 9px;
    font-size: 11px;
}
QPushButton#TagChip:hover { background: #efe6d9; border-color: #e7d3bc; color: #865127; }

/* 简介页标签池：未选是纸白细边，已选是淡赭石底 + 赭石字 */
QPushButton#PoolChip {
    border: 1px solid #e6e1d6;
    background: #fbfaf6;
    color: #5c564b;
    border-radius: 11px;
    padding: 0 11px;
    font-size: 11px;
}
QPushButton#PoolChip:hover { background: #f5f1e8; border-color: #d8ccb9; color: #1c1a15; }
QPushButton#PoolChip:checked {
    background: #f0e4d5;
    border-color: #e0c9ae;
    color: #865127;
    font-weight: 600;
}
QPushButton#PoolChip:checked:hover { background: #ecdfcd; border-color: #d8bda0; }

/* 简介页标签区（位于标题 / 评分下方、操作按钮上方） */
QFrame#TagSection {
    background: #f7f4ee;
    border: 1px solid #ebe5d8;
    border-radius: 8px;
}
/* 简介页「添加」展开的常用小池面板 / 自定义标签入口 */
QFrame#TagAddPanel {
    background: #fdfcf9;
    border: 1px solid #e6e1d6;
    border-radius: 8px;
}
QToolButton#ChipRemoveBtn {
    border: none;
    background: transparent;
    color: #a39b8c;
    font-size: 13px;
    padding: 0;
}
QToolButton#ChipRemoveBtn:hover { color: #865127; }
QPushButton#CustomTagBtn {
    border: 1px dashed #c9c0af;
    background: transparent;
    color: #6b6458;
    border-radius: 11px;
    padding: 0 12px;
    font-size: 11px;
}
QPushButton#CustomTagBtn:hover {
    background: #efe9dd;
    border-color: #a9987f;
    color: #1c1a15;
}

/* ---------- 卡片 ---------- */
QFrame#Card {
    background: #fbfaf6;
    border: 1px solid #e1dcd0;
    border-radius: 8px;
}
QFrame#ShelfSidebar {
    background: #f7f4ee;
    border: 1px solid #ebe5d8;
    border-radius: 10px;
}

/* ---------- 类型角标：小说用淡赭石强调，漫画用中性纸色 ---------- */
QLabel#TypeBadge {
    color: #865127;
    background: #f0e4d5;
    border: 1px solid #e7d3bc;
    border-radius: 9px;
    padding: 0 7px;
    font-size: 10px;
    font-weight: 600;
}
QLabel#TypeBadgeMuted {
    color: #8c8578;
    background: #f1eee6;
    border: 1px solid #e6e2d7;
    border-radius: 9px;
    padding: 0 7px;
    font-size: 10px;
}
QLabel#Pill {
    color: #8c8578;
    background: #f1eee6;
    border: 1px solid #e6e2d7;
    border-radius: 11px;
    padding: 0 10px;
    font-size: 10px;
}

/* ---------- 筛选胶囊（全部 / 漫画 / 小说） ---------- */
QPushButton#Chip {
    border: 1px solid transparent;
    background: transparent;
    color: #8c8578;
    border-radius: 14px;
    padding: 5px 14px;
    font-size: 12px;
}
QPushButton#Chip:hover { background: rgba(28, 26, 21, 0.05); color: #4a453b; }
QPushButton#Chip:checked {
    background: #f0e4d5;
    border-color: #e7d3bc;
    color: #865127;
    font-weight: 600;
}
QPushButton#Chip:disabled {
    background: transparent;
    border-color: transparent;
    color: #c3bbac;
    font-weight: 400;
}

/* ---------- 占位元素 ---------- */
QFrame#PlaceholderLine { background: #ece8dd; border: none; border-radius: 4px; }
QFrame#TimelineDot { background: #9a5f2f; border: none; border-radius: 3px; }
QFrame#StatBar { background: #e5dfd2; border: none; border-radius: 3px; }
QFrame#StatBarAccent { background: #9a5f2f; border: none; border-radius: 3px; }
QFrame#StatBarMuted { background: #efece4; border: none; border-radius: 3px; }

/* ---------- 阅读页（第 10 步）：统计小卡片 + 柱状图日期 ---------- */
QFrame#StatTile {
    background: #f7f4ee;
    border: 1px solid #ebe5d8;
    border-radius: 7px;
}
QLabel#StatTileValue { color: #1c1a15; font-size: 18px; font-weight: 600; background: transparent; }
QLabel#StatTileLabel { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#ChartDay      { color: #a39b8c; font-size: 9px; background: transparent; }

/* ---------- 阅读页（第 20 步）：月报 + 热力图 ---------- */
QLabel#MonthHeroValue { color: #1c1a15; font-size: 22px; font-weight: 600; background: transparent; }
QLabel#MonthHeroLabel { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#MonthRank      { color: #a39b8c; font-size: 11px; background: transparent; }
QToolButton#MonthNavBtn {
    background: #f7f4ee;
    border: 1px solid #ebe5d8;
    border-radius: 6px;
    color: #6b6458;
    font-size: 16px;
    font-weight: 600;
    padding: 0;
}
QToolButton#MonthNavBtn:hover { background: #f0e4d5; border-color: #e7d3bc; color: #865127; }
QToolButton#MonthNavBtn:pressed { background: #e9dbc9; }
QToolButton#MonthNavBtn:disabled { background: transparent; border-color: #efece4; color: #c3bbac; }

/* ---------- 小巧的进度条 ---------- */
QProgressBar#Progress {
    background: #ece8dd;
    border: none;
    border-radius: 3px;
    max-height: 5px;
}
QProgressBar#Progress::chunk {
    background: #9a5f2f;
    border-radius: 3px;
}

/* ---------- 顶部工具栏按钮 ---------- */
QToolButton#ToolBtn {
    border: none;
    background: transparent;
    color: #4a453b;
    font-size: 12px;
    padding: 0 9px;
    border-radius: 7px;
}
QToolButton#ToolBtn:hover { background: rgba(28, 26, 21, 0.06); color: #1c1a15; }
QToolButton#ToolBtn:pressed { background: rgba(28, 26, 21, 0.10); }
QToolButton#ToolBtn:checked {
    background: #f0e4d5;
    color: #865127;
    font-weight: 600;
}

/* ---------- 书架卡片悬停 / 空状态按钮 / 右下角 Toast ---------- */
/* 卡片悬停底色由 BookCard::paintEvent 自绘，不用 QSS :hover（透明分层窗口下会留 1px 残线） */
QPushButton#PrimaryBtn {
    background: #9a5f2f;
    color: #fbfaf6;
    border: none;
    border-radius: 7px;
    padding: 0 18px;
    font-size: 12px;
    font-weight: 600;
}
QPushButton#PrimaryBtn:hover { background: #865127; }
QPushButton#PrimaryBtn:pressed { background: #74441f; }

QLabel#Toast {
    background: #2b261f;
    border: 1px solid rgba(217, 185, 140, 0.36);
    border-radius: 14px;
    padding: 9px 18px;
    color: #f6f1e6;
    font-family: "Microsoft YaHei UI";
    font-size: 12px;
}

QToolButton#PrimaryToolBtn {
    border: none;
    background: #9a5f2f;
    color: #fbfaf6;
    font-size: 12px;
    font-weight: 600;
    padding: 0 11px;
    border-radius: 7px;
}
QToolButton#PrimaryToolBtn:hover { background: #865127; }
QToolButton#PrimaryToolBtn:pressed { background: #74441f; }

QToolButton#SearchBtn {
    border: none;
    background: transparent;
    border-radius: 14px;
    padding: 0;
}
QToolButton#SearchBtn:hover { background: rgba(28, 26, 21, 0.06); }
QToolButton#SearchBtn:pressed { background: rgba(28, 26, 21, 0.10); }

QLineEdit#SearchEdit {
    background: rgba(251, 250, 246, 0.92);
    border: 1px solid #e1dcd0;
    border-radius: 14px;
    padding: 0 11px;
    color: #1c1a15;
    font-size: 12px;
    selection-background-color: #e6d6c2;
    selection-color: #1c1a15;
}
QLineEdit#SearchEdit:focus { border: 1px solid #c2a382; }

/* ---------- 设置页 ---------- */
QPushButton#SettingsNav {
    border: none;
    background: transparent;
    color: #4a453b;
    font-size: 12px;
    text-align: left;
    padding: 0 12px;
    border-radius: 6px;
}
QPushButton#SettingsNav:hover { background: rgba(28, 26, 21, 0.05); color: #1c1a15; }
QPushButton#SettingsNav:checked {
    background: #f0e4d5;
    color: #865127;
    font-weight: 600;
}
QFrame#SettingLine { background: #eeeae0; border: none; }
QPushButton#DangerBtn {
    border: 1px solid #e5c4bd;
    background: #fbfaf6;
    color: #a8443a;
    border-radius: 7px;
    padding: 0 14px;
    font-size: 12px;
}
QPushButton#DangerBtn:hover { background: #f7e9e6; color: #8e352c; }
QPushButton#DangerBtn:pressed { background: #f0dcd8; }

/* ---------- 溢出菜单 ---------- */
QMenu {
    background: #fbfaf6;
    border: 1px solid #e1dcd0;
    border-radius: 8px;
    padding: 6px;
    color: #1c1a15;
    font-size: 12px;
}
QMenu::item { padding: 7px 24px 7px 12px; border-radius: 4px; }
QMenu::item:selected { background: #efe6d9; }
QMenu::item:disabled { color: #b3ab9c; }
QMenu::separator { height: 1px; background: #e9e5da; margin: 5px 8px; }
)QSS"));
}

QWidget *AppShell::pageStack() const
{
    return m_stack;
}

void AppShell::showPage(int index)
{
    if (index < 0 || index > 2)
        return;
    const bool fromDetail = (m_detail && m_stack->currentWidget() == m_detail);
    m_currentPage = index;
    m_stack->setCurrentIndex(index);
    m_sideBar->setCurrentIndex(index);
    m_topBar->setPage(index);
    if (m_settings) {
        // 记住上次停留的主页面，给「启动时打开 = 上次停留的页面」用（简介页不算）
        m_settings->setLastPage(index == 1 ? QStringLiteral("shelf")
                                           : index == 2 ? QStringLiteral("settings")
                                                        : QStringLiteral("reading"));
    }
    if (index == 0) {
        // 阅读页每次切回来都重查真实进度 / 待读 / 历史 / 统计；从简介返回时保留滚动位置
        if (fromDetail)
            m_reading->reloadKeepingScroll();
        else
            m_reading->reload();
    }
    if (index == 1) {
        // 切回书架不无条件重建卡片（避免每次切页都闪一下）；只有简介页 / 阅读窗口 / 导入真的改过数据才重查
        if (m_shelfDirty) {
            m_shelf->reloadKeepingScroll();
            m_shelfDirty = false;
        }
        syncShelfToolState();
    }
    emit contentScrolled();   // 切页后毛玻璃快照要重新抓
}

void AppShell::showBookDetail(qint64 bookId)
{
    if (!m_detail)
        return;
    if (!m_detail->loadBook(bookId))
        return;
    m_currentPage = 3;   // 简介页是页面栈里的第 4 页，左侧导航仍高亮“书架”
    m_stack->setCurrentWidget(m_detail);
    m_sideBar->setCurrentIndex(1);
    m_topBar->setPage(3);
    emit contentScrolled();
}

void AppShell::onToolTriggered(const QString &id, const QPoint &globalPos)
{
    if (id == QLatin1String("detail_back")) {
        showPage(1);
        return;
    }
    if (id == QLatin1String("import")) {
        showImportMenu(globalPos);
        return;
    }
    if (id == QLatin1String("view_grid")) {
        m_shelf->setViewMode(ShelfPage::ViewMode::Grid);
        if (m_settings)
            m_settings->setShelfDefaultView(QStringLiteral("grid"));
        syncShelfToolState();
        return;
    }
    if (id == QLatin1String("view_list")) {
        m_shelf->setViewMode(ShelfPage::ViewMode::List);
        if (m_settings)
            m_settings->setShelfDefaultView(QStringLiteral("list"));
        syncShelfToolState();
        return;
    }
    if (id == QLatin1String("sort")) {
        showSortMenu(globalPos);
        return;
    }
    if (id == QLatin1String("filter")) {
        showFilterMenu(globalPos);
        return;
    }
    if (id == QLatin1String("convert_script")) {
        m_shelf->toggleScriptConversion();
        return;
    }
    if (id == QLatin1String("batch_edit")) {
        m_shelf->setBatchMode(!(m_shelf->batchMode() && !m_shelf->episodeManageMode()));
        syncShelfToolState();
        return;
    }
    if (id == QLatin1String("episode_manage")) {
        m_shelf->setEpisodeManageMode(!(m_shelf->batchMode() && m_shelf->episodeManageMode()));
        syncShelfToolState();
        return;
    }
    if (id == QLatin1String("continue")) {
        if (!m_reading->openMostRecent())
            showToast(L10n::ui(QStringLiteral("当前筛选下还没有阅读进度，先从书架挑一本开始吧")));
        return;
    }
    if (id == QLatin1String("want_read")) {
        showWantReadMenu(globalPos);
        return;
    }
}

void AppShell::syncShelfToolState()
{
    if (!m_shelf || !m_topBar || m_currentPage != 1)
        return;
    const bool isGrid = m_shelf->viewMode() == ShelfPage::ViewMode::Grid;
    m_topBar->setToolChecked(QStringLiteral("view_grid"), isGrid);
    m_topBar->setToolChecked(QStringLiteral("view_list"), !isGrid);
    m_topBar->setToolChecked(QStringLiteral("batch_edit"),
                             m_shelf->batchMode() && !m_shelf->episodeManageMode());
    m_topBar->setToolChecked(QStringLiteral("episode_manage"),
                             m_shelf->batchMode() && m_shelf->episodeManageMode());
}

void AppShell::installShortcuts()
{
    auto add = [this](const QString &keys, Qt::ShortcutContext context, std::function<void()> action) {
        auto *shortcut = new QShortcut(QKeySequence(keys), this);
        shortcut->setContext(context);
        connect(shortcut, &QShortcut::activated, this, [action] { action(); });
    };

    // 全局：主窗口不激活（阅读窗口在前台）时也生效
    add(QStringLiteral("Ctrl+O"), Qt::ApplicationShortcut, [this] { triggerImportShortcut(); });
    add(QStringLiteral("Alt+W"), Qt::ApplicationShortcut, [this] { triggerAddWantRead(); });
    add(QStringLiteral("Ctrl+Shift+P"), Qt::ApplicationShortcut, [this] { togglePrivacyShortcut(); });

    // 书架（Ctrl+T 已在构造函数里接入）
    add(QStringLiteral("Ctrl+F"), Qt::WindowShortcut, [this] {
        if (m_currentPage == 1 && m_topBar)
            m_topBar->openSearch();
    });
    add(QStringLiteral("Ctrl+1"), Qt::WindowShortcut, [this] { triggerShelfViewShortcut(true); });
    add(QStringLiteral("Ctrl+2"), Qt::WindowShortcut, [this] { triggerShelfViewShortcut(false); });

    // 简介页
    add(QStringLiteral("Ctrl+D"), Qt::WindowShortcut, [this] { triggerFavoriteShortcut(); });
    add(QStringLiteral("Escape"), Qt::WindowShortcut, [this] {
        if (m_currentPage == 3 && m_detail) {
            if (!m_detail->handleEscapeKey())
                showPage(1);
        }
    });
}

void AppShell::triggerImportShortcut()
{
    if (m_importRunning) {
        showToast(L10n::ui(QStringLiteral("已有导入任务在进行，请稍候…")));
        return;
    }
    if (QWidget *w = window()) {
        if (w->isMinimized())
            w->showNormal();
        w->raise();
        w->activateWindow();
    }
    QPoint anchor = m_topBar ? m_topBar->toolAnchor(QStringLiteral("import")) : QPoint();
    if (anchor.isNull())
        anchor = QCursor::pos();
    showImportMenu(anchor);
}

void AppShell::triggerAddWantRead()
{
    if (m_currentPage == 3 && m_detail) {
        m_detail->addToReadingListShortcut();
        return;
    }
    if (m_currentPage == 0 && m_reading) {
        m_reading->addMostRecentToReadingList();
        return;
    }
    if (m_currentPage == 1 && m_shelf) {
        m_shelf->addCurrentToReadingList();
        return;
    }
    showToast(L10n::ui(QStringLiteral("在书架、阅读页或简介页按 Alt+W 可把当前书籍加入待读")), 3600);
}

void AppShell::togglePrivacyShortcut()
{
    if (!m_settings)
        return;
    const bool next = !m_settings->privacyMode();
    m_settings->setPrivacyMode(next);
    showToast(next ? L10n::ui(QStringLiteral("隐私模式已开启：封面与阅读历史已隐藏"))
                   : L10n::ui(QStringLiteral("隐私模式已关闭")), 2600);
    if (m_currentPage == 2 && m_settingsPage)
        m_settingsPage->refreshCurrentCategory();
}

void AppShell::triggerFavoriteShortcut()
{
    if (m_currentPage == 3 && m_detail) {
        m_detail->toggleFavoriteShortcut();
        return;
    }
    showToast(L10n::ui(QStringLiteral("打开书籍简介后，按 Ctrl+D 即可收藏或取消收藏当前书籍")), 3600);
}

void AppShell::triggerShelfViewShortcut(bool grid)
{
    if (m_currentPage != 1 || !m_shelf)
        return;
    const ShelfPage::ViewMode target = grid ? ShelfPage::ViewMode::Grid : ShelfPage::ViewMode::List;
    if (m_shelf->viewMode() == target)
        return;
    m_shelf->setViewMode(target);
    if (m_settings)
        m_settings->setShelfDefaultView(grid ? QStringLiteral("grid") : QStringLiteral("list"));
    syncShelfToolState();
    showToast(grid ? L10n::ui(QStringLiteral("已切换为网格视图")) : L10n::ui(QStringLiteral("已切换为列表视图")), 1500);
}

void AppShell::showImportMenu(const QPoint &globalPos)
{
    if (m_importRunning) {
        showToast(L10n::ui(QStringLiteral("已有导入任务在进行，请稍候…")));
        return;
    }

    QMenu menu(this);
    Theme::polishMenu(&menu);
    QAction *filesAct = menu.addAction(L10n::ui(QStringLiteral("导入文件（漫画 CBZ / CBR / ZIP / RAR / 7Z、小说 TXT）…")));
    QAction *folderAct = menu.addAction(L10n::ui(QStringLiteral("导入文件夹…")));
    QAction *collectionAct = menu.addAction(L10n::ui(QStringLiteral("导入并创建分组…")));
    QAction *chosen = menu.exec(globalPos);
    if (!chosen)
        return;

    const QString startDir = m_lastImportDir.isEmpty() ? QDir::homePath() : m_lastImportDir;
    if (chosen == collectionAct) {
        bool ok = false;
        const QString name = PaperDialog::getText(this, L10n::ui(QStringLiteral("导入并创建分组")),
                                                  L10n::ui(QStringLiteral("分组名称：")), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        Collection c;
        c.name = name.trimmed();
        c.kind = CollectionKind::Unordered;
        QString error;
        const qint64 collectionId = OrganizationDao(*m_database).createCollection(c, &error);
        if (collectionId <= 0) {
            showToast(L10n::ui(QStringLiteral("新建分组失败：%1")).arg(error), 6000);
            return;
        }
        const QStringList files = QFileDialog::getOpenFileNames(
                    this, L10n::ui(QStringLiteral("导入到分组「%1」").arg(c.name)), startDir,
                    L10n::ui(QStringLiteral("支持的文件 (*.cbz *.cbr *.zip *.rar *.7z *.txt);;漫画压缩包 (*.cbz *.cbr *.zip *.rar *.7z);;小说文本 (*.txt);;所有文件 (*)")));
        if (files.isEmpty())
            return;
        m_lastImportDir = QFileInfo(files.first()).absolutePath();
        startImport(files, collectionId);
        return;
    }
    if (chosen == filesAct) {
        // 默认筛选项要同时包含漫画包和 TXT 小说，否则用户在文件对话框里看不到 .txt 小说文件
        const QStringList files = QFileDialog::getOpenFileNames(
                    this, L10n::ui(QStringLiteral("导入文件")), startDir,
                    L10n::ui(QStringLiteral("支持的文件 (*.cbz *.cbr *.zip *.rar *.7z *.txt);;漫画压缩包 (*.cbz *.cbr *.zip *.rar *.7z);;小说文本 (*.txt);;所有文件 (*)")));
        if (files.isEmpty())
            return;
        m_lastImportDir = QFileInfo(files.first()).absolutePath();
        startImport(files);
    } else if (chosen == folderAct) {
        const QString folder = QFileDialog::getExistingDirectory(
                    this, L10n::ui(QStringLiteral("导入漫画文件夹")), startDir);
        if (folder.isEmpty())
            return;
        m_lastImportDir = QFileInfo(folder).absolutePath();
        promptFolderImport(folder);
    }
}

qint64 AppShell::ensureCollectionId(const QString &name, QString *error)
{
    const QString cleanName = name.trimmed();
    if (cleanName.isEmpty()) {
        if (error)
            *error = QStringLiteral("分组名称不能为空");
        return -1;
    }
    if (!m_database || !m_database->isOpen()) {
        if (error)
            *error = QStringLiteral("书库数据库未打开");
        return -1;
    }
    OrganizationDao org(*m_database);
    const QList<Collection> existing = org.listCollections();
    for (const Collection &c : existing) {
        if (c.parentId == 0 && c.name.trimmed() == cleanName)
            return c.id;
    }
    Collection collection;
    collection.name = cleanName;
    collection.kind = CollectionKind::Unordered;
    return org.createCollection(collection, error);
}

void AppShell::promptFolderImport(const QString &folderPath)
{
    if (folderPath.trimmed().isEmpty())
        return;
    if (!m_database || !m_database->isOpen()) {
        showToast(L10n::ui(QStringLiteral("导入失败：书库数据库未打开")), 6000);
        return;
    }
    if (m_importRunning) {
        showToast(L10n::ui(QStringLiteral("已有导入任务在进行，请稍候…")));
        return;
    }

    const QString zipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
    const FolderImportAnalysis analysis = ImportFolderAnalyzer::analyze(folderPath, zipEncoding);
    FolderImportPlan plan;
    if (!ImportFolderDialog::getPlan(this, analysis, &plan))
        return;
    const QStringList paths = plan.paths();
    if (paths.isEmpty())
        return;

    switch (plan.mode) {
    case FolderImportMode::Episodes:
        startEpisodeImport(plan.name, paths);
        break;
    case FolderImportMode::Group: {
        QString error;
        const qint64 collectionId = ensureCollectionId(plan.name, &error);
        if (collectionId <= 0) {
            showToast(L10n::ui(QStringLiteral("新建分组失败：%1")).arg(error), 6000);
            return;
        }
        startImport(paths, collectionId);
        break;
    }
    case FolderImportMode::SubfolderGroups: {
        QHash<QString, QString> groups;
        for (const FolderImportItem &item : plan.items) {
            const QString group = item.groupName.trimmed();
            if (group.isEmpty())
                continue;
            groups.insert(QDir::cleanPath(QFileInfo(item.path).absoluteFilePath()), group);
        }
        startFolderGroupsImport(paths, groups);
        break;
    }
    case FolderImportMode::Singles:
    default:
        startImport(paths);
        break;
    }
}

void AppShell::startImport(const QStringList &paths, qint64 targetCollectionId)
{
    launchImport(paths, targetCollectionId, QHash<QString, QString>(), QString());
}

void AppShell::startEpisodeImport(const QString &title, const QStringList &paths)
{
    launchImport(paths, 0, QHash<QString, QString>(), title.trimmed());
}

void AppShell::startFolderGroupsImport(const QStringList &paths, const QHash<QString, QString> &groups)
{
    launchImport(paths, 0, groups, QString());
}

void AppShell::launchImport(const QStringList &paths, qint64 targetCollectionId,
                            const QHash<QString, QString> &subfolderGroups,
                            const QString &episodeTitle)
{
    if (paths.isEmpty())
        return;
    if (!m_database || !m_database->isOpen()) {
        showToast(L10n::ui(QStringLiteral("导入失败：书库数据库未打开")), 6000);
        return;
    }
    if (m_importRunning) {
        showToast(L10n::ui(QStringLiteral("已有导入任务在进行，请稍候…")));
        return;
    }

    ImportOptions options;
    if (m_settings) {
        options.fileTransferRule = m_settings->fileTransferRule();
        options.zipEncoding = m_settings->zipEncoding();
        options.coverRule = m_settings->coverExtractRule();
        options.coverIndex = m_settings->coverExtractIndex();
        options.autoMetadata = m_settings->importAutoMetadata();
    }

    m_importRunning = true;
    m_importQueue = new ImportQueue(m_database->path(), m_libraryRoot, options, this);
    connect(m_importQueue, &ImportQueue::progress, this,
            [this](int done, int total, const QString &path) {
        showToast(L10n::ui(QStringLiteral("正在导入 %1 / %2 · %3"))
                          .arg(done).arg(total).arg(QFileInfo(path).fileName()), 0);
    });
    connect(m_importQueue, &ImportQueue::failed, this, [this](const QString &error) {
        showToast(L10n::ui(QStringLiteral("导入失败：%1")).arg(error), 6000);
    });
    connect(m_importQueue, &ImportQueue::batchFinished, this,
            [this, targetCollectionId, subfolderGroups, episodeTitle](const ImportSummary &summary) {
        m_shelfDirty = false;
        OrganizationDao org(*m_database);
        QStringList groupErrors;
        QSet<QString> assignedGroups;

        auto addBooksToCollection = [&](qint64 collectionId, const QList<qint64> &bookIds) {
            int nextOrder = org.booksInCollection(collectionId).size();
            for (qint64 bookId : bookIds) {
                if (org.addBookToCollection(collectionId, bookId, nextOrder))
                    ++nextOrder;
            }
        };

        if (targetCollectionId > 0) {
            QList<qint64> importedIds;
            for (const ImportResult &r : summary.results) {
                if (r.status == ImportStatus::Imported && r.bookId > 0)
                    importedIds << r.bookId;
            }
            if (!importedIds.isEmpty())
                addBooksToCollection(targetCollectionId, importedIds);
        }

        if (!subfolderGroups.isEmpty()) {
            QHash<QString, qint64> collectionIds;
            for (const ImportResult &r : summary.results) {
                if (r.status != ImportStatus::Imported || r.bookId <= 0)
                    continue;
                const QString source = QDir::cleanPath(QFileInfo(r.sourcePath).absoluteFilePath());
                const QString groupName = subfolderGroups.value(source).trimmed();
                if (groupName.isEmpty())
                    continue;
                qint64 collectionId = collectionIds.value(groupName);
                if (collectionId <= 0) {
                    QString error;
                    collectionId = ensureCollectionId(groupName, &error);
                    if (collectionId <= 0) {
                        groupErrors << L10n::ui(QStringLiteral("建立分组「%1」失败：%2")).arg(groupName, error);
                        continue;
                    }
                    collectionIds.insert(groupName, collectionId);
                }
                const int nextOrder = org.booksInCollection(collectionId).size();
                if (org.addBookToCollection(collectionId, r.bookId, nextOrder)) {
                    assignedGroups.insert(groupName);
                } else {
                    groupErrors << L10n::ui(QStringLiteral("把《%1》加入分组「%2」失败")).arg(r.title, groupName);
                }
            }
        }

        m_shelf->reload();

        QString msg;
        if (!episodeTitle.isEmpty()) {
            msg = summary.results.isEmpty()
                    ? L10n::ui(QStringLiteral("导入结束，但没有产生可用的合集"))
                    : summary.results.first().message;
        } else {
            msg = L10n::ui(QStringLiteral("导入完成：新增 %1，重复 %2，不支持 %3，失败 %4"))
                    .arg(summary.imported()).arg(summary.duplicates())
                    .arg(summary.unsupported()).arg(summary.failed());
            if (!subfolderGroups.isEmpty() && !assignedGroups.isEmpty()) {
                msg += L10n::ui(QStringLiteral("\n已按子文件夹建立 %1 个分组"))
                        .arg(assignedGroups.size());
            }
        }
        if (!groupErrors.isEmpty())
            msg += L10n::ui(QStringLiteral("\n%1")).arg(groupErrors.first());
        for (const ImportResult &r : summary.results) {
            if (r.status == ImportStatus::Failed && episodeTitle.isEmpty()) {
                msg += L10n::ui(QStringLiteral("\n失败：%1（%2）")).arg(QFileInfo(r.sourcePath).fileName(), r.message);
                break;
            }
        }
        if (summary.failed() > 0)
            msg += L10n::ui(QStringLiteral("\n失败记录已写入 quarantine/import_failures.log"));
        showToast(msg, 7000);
    });
    connect(m_importQueue, &ImportQueue::queueIdle, this, [this] {
        if (m_importQueue) {
            m_importQueue->deleteLater();
            m_importQueue = nullptr;
        }
        m_importRunning = false;
    });
    if (episodeTitle.isEmpty())
        m_importQueue->enqueue(paths);
    else
        m_importQueue->enqueueEpisodes(episodeTitle, paths);
}

void AppShell::showSortMenu(const QPoint &globalPos)
{
    if (!m_shelf)
        return;
    QMenu menu(this);
    Theme::polishMenu(&menu);
    auto *group = new QActionGroup(&menu);
    group->setExclusive(true);

    struct SortDef { QString label; ShelfQuery::Sort sort; };
    const QList<SortDef> defs = {
        { L10n::ui(QStringLiteral("最近更新")), ShelfQuery::Sort::UpdatedDesc },
        { L10n::ui(QStringLiteral("最近添加")), ShelfQuery::Sort::CreatedDesc },
        { L10n::ui(QStringLiteral("标题 A - Z")), ShelfQuery::Sort::TitleAsc },
        { L10n::ui(QStringLiteral("出版时间")), ShelfQuery::Sort::PublishedDesc },
        { L10n::ui(QStringLiteral("收藏级别")), ShelfQuery::Sort::FavoriteDesc },
        { L10n::ui(QStringLiteral("最近阅读")), ShelfQuery::Sort::LastReadDesc },
        { L10n::ui(QStringLiteral("阅读次数")), ShelfQuery::Sort::ReadCountDesc },
        { L10n::ui(QStringLiteral("文件大小")), ShelfQuery::Sort::FileSizeDesc },
    };
    for (const SortDef &def : defs) {
        QAction *act = menu.addAction(def.label);
        act->setCheckable(true);
        act->setChecked(m_shelf->sortMode() == def.sort);
        group->addAction(act);
        const ShelfQuery::Sort sort = def.sort;
        connect(act, &QAction::triggered, this, [this, sort] {
            m_shelf->setSortMode(sort);
            if (m_settings)
                m_settings->setShelfDefaultSort(sortToKey(sort));
        });
    }
    menu.exec(globalPos);
}

void AppShell::showFilterMenu(const QPoint &globalPos)
{
    if (!m_shelf)
        return;
    QMenu menu(this);
    Theme::polishMenu(&menu);
    menu.setMinimumWidth(250);

    auto addSection = [&menu](const QString &text) {
        QAction *a = menu.addAction(text);
        a->setEnabled(false);
    };

    // ---- 阅读状态 ----
    addSection(L10n::ui(QStringLiteral("阅读状态")));
    {
        auto *group = new QActionGroup(&menu);
        group->setExclusive(true);
        struct StateDef { QString label; ShelfQuery::ReadState state; };
        const QList<StateDef> defs = {
            { L10n::ui(QStringLiteral("不限")), ShelfQuery::ReadState::Any },
            { L10n::ui(QStringLiteral("未读")), ShelfQuery::ReadState::Unread },
            { L10n::ui(QStringLiteral("在读")), ShelfQuery::ReadState::Reading },
            { L10n::ui(QStringLiteral("已读完")), ShelfQuery::ReadState::Finished },
        };
        for (const StateDef &def : defs) {
            QAction *act = menu.addAction(def.label);
            act->setCheckable(true);
            act->setChecked(m_shelf->readStateFilter() == def.state);
            group->addAction(act);
            const ShelfQuery::ReadState state = def.state;
            connect(act, &QAction::triggered, this, [this, state] { m_shelf->setReadStateFilter(state); });
        }
    }
    menu.addSeparator();

    // ---- 标签（多选 + AND/OR） ----
    QMenu *tagMenu = menu.addMenu(L10n::ui(QStringLiteral("标签筛选  ›")));
    tagMenu->setStyleSheet(Theme::menuStyle());
    Theme::polishMenu(tagMenu);
    if (m_database && m_database->isOpen()) {
        OrganizationDao org(*m_database);
        const QList<Tag> tags = org.listTags();
        if (tags.isEmpty()) {
            QAction *none = tagMenu->addAction(L10n::ui(QStringLiteral("还没有标签（可在简介页添加）")));
            none->setEnabled(false);
        } else {
            QAction *andAct = tagMenu->addAction(L10n::ui(QStringLiteral("同时满足全部选中标签（AND）")));
            QAction *orAct = tagMenu->addAction(L10n::ui(QStringLiteral("满足任一选中标签（OR）")));
            andAct->setCheckable(true);
            orAct->setCheckable(true);
            andAct->setChecked(m_shelf->tagMatchAll());
            orAct->setChecked(!m_shelf->tagMatchAll());
            auto *modeGroup = new QActionGroup(tagMenu);
            modeGroup->setExclusive(true);
            modeGroup->addAction(andAct);
            modeGroup->addAction(orAct);
            connect(andAct, &QAction::triggered, this, [this] {
                m_shelf->setTagFilter(m_shelf->tagFilter(), true);
            });
            connect(orAct, &QAction::triggered, this, [this] {
                m_shelf->setTagFilter(m_shelf->tagFilter(), false);
            });
            tagMenu->addSeparator();
            const QList<qint64> active = m_shelf->tagFilter();
            for (const Tag &tag : tags) {
                QAction *act = tagMenu->addAction(tag.name);
                act->setCheckable(true);
                act->setChecked(active.contains(tag.id));
                const qint64 tagId = tag.id;
                connect(act, &QAction::triggered, this, [this, tagId] { m_shelf->toggleTagFilter(tagId); });
            }
            tagMenu->addSeparator();
            QAction *clearAct = tagMenu->addAction(L10n::ui(QStringLiteral("清除标签筛选")));
            clearAct->setEnabled(!active.isEmpty());
            connect(clearAct, &QAction::triggered, this, [this] { m_shelf->clearTagFilter(); });
        }
    }

    // ---- 手动分类（树） ----
    QMenu *catMenu = menu.addMenu(L10n::ui(QStringLiteral("手动分类  ›")));
    catMenu->setStyleSheet(Theme::menuStyle());
    Theme::polishMenu(catMenu);
    if (m_database && m_database->isOpen()) {
        OrganizationDao org(*m_database);
        const QList<Category> cats = org.listCategories();
        if (cats.isEmpty()) {
            QAction *none = catMenu->addAction(L10n::ui(QStringLiteral("还没有分类（可在书卡右键菜单新建）")));
            none->setEnabled(false);
        } else {
            QAction *allAct = catMenu->addAction(L10n::ui(QStringLiteral("全部分类")));
            allAct->setCheckable(true);
            allAct->setChecked(m_shelf->categoryFilter() == 0);
            connect(allAct, &QAction::triggered, this, [this] { m_shelf->setCategoryFilter(0); });
            catMenu->addSeparator();
            auto *group = new QActionGroup(catMenu);
            group->setExclusive(true);
            std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
                for (const Category &c : cats) {
                    if (c.parentId != parentId)
                        continue;
                    QAction *act = catMenu->addAction(QString(depth * 2, QChar(0x3000)) + c.name);
                    act->setCheckable(true);
                    act->setChecked(m_shelf->categoryFilter() == c.id);
                    group->addAction(act);
                    const qint64 id = c.id;
                    connect(act, &QAction::triggered, this, [this, id] { m_shelf->setCategoryFilter(id); });
                    addTree(c.id, depth + 1);
                }
            };
            addTree(0, 0);
        }
    }

    // ---- 收藏夹（树） ----
    QMenu *favMenu = menu.addMenu(L10n::ui(QStringLiteral("收藏夹  ›")));
    favMenu->setStyleSheet(Theme::menuStyle());
    Theme::polishMenu(favMenu);
    if (m_database && m_database->isOpen()) {
        OrganizationDao org(*m_database);
        const QList<FavoriteFolder> folders = org.listFavoriteFolders();
        QAction *favOnlyAct = favMenu->addAction(L10n::ui(QStringLiteral("只看收藏（评分 > 0 或已进收藏夹）")));
        favOnlyAct->setCheckable(true);
        favOnlyAct->setChecked(m_shelf->favoriteOnlyFilter());
        connect(favOnlyAct, &QAction::triggered, this, [this](bool checked) {
            m_shelf->setFavoriteOnlyFilter(checked);
        });
        favMenu->addSeparator();
        if (folders.isEmpty()) {
            QAction *none = favMenu->addAction(L10n::ui(QStringLiteral("还没有收藏夹（可在书卡右键菜单新建）")));
            none->setEnabled(false);
        } else {
            QAction *allAct = favMenu->addAction(L10n::ui(QStringLiteral("全部收藏夹")));
            allAct->setCheckable(true);
            allAct->setChecked(m_shelf->favoriteFolderFilter() == 0);
            connect(allAct, &QAction::triggered, this, [this] { m_shelf->setFavoriteFolderFilter(0); });
            favMenu->addSeparator();
            auto *group = new QActionGroup(favMenu);
            group->setExclusive(true);
            std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
                for (const FavoriteFolder &f : folders) {
                    if (f.parentId != parentId)
                        continue;
                    QAction *act = favMenu->addAction(QString(depth * 2, QChar(0x3000)) + f.name);
                    act->setCheckable(true);
                    act->setChecked(m_shelf->favoriteFolderFilter() == f.id);
                    group->addAction(act);
                    const qint64 id = f.id;
                    connect(act, &QAction::triggered, this, [this, id] { m_shelf->setFavoriteFolderFilter(id); });
                    addTree(f.id, depth + 1);
                }
            };
            addTree(0, 0);
        }
    }

    menu.addSeparator();
    QAction *clearAll = menu.addAction(L10n::ui(QStringLiteral("清除其他筛选条件")));
    clearAll->setEnabled(m_shelf->hasExtraFilters());
    connect(clearAll, &QAction::triggered, this, [this] {
        m_shelf->clearExtraFilters();
    });

    menu.exec(globalPos);
}

void AppShell::showWantReadMenu(const QPoint &globalPos)
{
    if (!m_database || !m_database->isOpen()) {
        showToast(L10n::ui(QStringLiteral("书库数据库未打开，无法添加待读")));
        return;
    }

    QSet<qint64> inList;
    for (const ReadingListItem &item : ReadingDao(*m_database).readingList())
        inList.insert(item.bookId);

    QString error;
    ShelfQuery query;
    query.sort = ShelfQuery::Sort::TitleAsc;
    const QList<BookSummary> books = BookDao(*m_database).list(query, &error);
    if (!error.isEmpty()) {
        showToast(L10n::ui(QStringLiteral("读取书库失败：%1")).arg(error), 6000);
        return;
    }

    QMenu menu(this);
    Theme::polishMenu(&menu);
    menu.setMinimumWidth(260);

    constexpr int kMaxMenuBooks = 20;
    int available = 0;
    int shown = 0;
    for (const BookSummary &summary : books) {
        if (inList.contains(summary.book.id))
            continue;
        ++available;
        if (shown >= kMaxMenuBooks)
            continue;
        const Book &book = summary.book;
        QAction *act = menu.addAction(QStringLiteral("《%1》    %2")
                                      .arg(book.title, bookTypeLabel(book.type)));
        const qint64 bookId = book.id;
        const QString title = book.title;
        connect(act, &QAction::triggered, this, [this, bookId, title] {
            QString addError;
            if (!ReadingDao(*m_database).addToReadingList(bookId, &addError)) {
                showToast(L10n::ui(QStringLiteral("加入待读失败：%1")).arg(addError), 6000);
                return;
            }
            m_reading->reload();
            showToast(L10n::ui(QStringLiteral("已加入待读：《%1》")).arg(title));
        });
        ++shown;
    }
    if (available == 0) {
        QAction *none = menu.addAction(L10n::ui(QStringLiteral("书库里的书都已经在待读清单里")));
        none->setEnabled(false);
    } else if (available > shown) {
        menu.addSeparator();
        QAction *more = menu.addAction(L10n::ui(QStringLiteral("还有 %1 本未列出，可在简介页点「加入待读」")).arg(available - shown));
        more->setEnabled(false);
    }
    menu.exec(globalPos);
}

void AppShell::showToast(const QString &text, int durationMs)
{
    if (!m_toast)
        return;
    m_toastTimer->stop();
    m_toastPlain = text;
    // 墨色圆角 Toast：左侧一枚赭石小圆点 + 中文正文；多行用 <br> 分隔
    QStringList escapedLines;
    const QStringList rawLines = text.split(QLatin1Char('\n'));
    for (const QString &line : rawLines)
        escapedLines.append(line.toHtmlEscaped());
    m_toast->setText(QStringLiteral(
        "<span style=\"color:#d9b98c;\">●</span>&nbsp;&nbsp;%1")
        .arg(escapedLines.join(QStringLiteral("<br>"))));
    positionToast();
    m_toast->show();
    m_toast->raise();
    if (durationMs > 0)
        m_toastTimer->start(durationMs);
}

void AppShell::positionToast()
{
    if (!m_toast)
        return;
    constexpr int kMaxW = 480;
    constexpr int kPadX = 18;
    constexpr int kBulletW = 24;
    const QFontMetrics fm(m_toast->font());
    const QStringList lines = m_toastPlain.split(QLatin1Char('\n'));
    int maxLineW = 0;
    for (const QString &line : lines)
        maxLineW = qMax(maxLineW, fm.horizontalAdvance(line));
    const int wantW = maxLineW + kPadX * 2 + kBulletW + 2;
    const int w = qBound(120, wantW, kMaxW);
    const int textAreaW = qMax(40, w - kPadX * 2 - kBulletW);
    int lineCount = 0;
    for (const QString &line : lines) {
        const int lw = fm.horizontalAdvance(line);
        lineCount += qMax(1, int((lw + textAreaW - 1) / textAreaW));
    }
    const int h = qMax(40, lineCount * fm.lineSpacing() + 22);
    m_toast->setFixedSize(w, h);
    const int x = qMax(12, width() - w - 26);
    const int y = qMax(12, height() - h - 26);
    m_toast->move(x, y);
}

void AppShell::scrollActiveByWheel(QWheelEvent *event)
{
    if (auto *page = qobject_cast<QScrollArea *>(m_stack->currentWidget())) {
        QCoreApplication::sendEvent(page->viewport(), event);
        event->accept();
    }
}

void AppShell::showOverflowMenu(const QPoint &globalPos)
{
    QMenu menu(this);
    Theme::polishMenu(&menu);
    menu.setMinimumWidth(268);

    auto addActionRow = [this, &menu](const QString &text, const QString &shortcut,
                                      std::function<void()> action) {
        const QString label = shortcut.isEmpty()
                ? text
                : QStringLiteral("%1    %2").arg(text, shortcut);
        QAction *act = menu.addAction(label);
        connect(act, &QAction::triggered, this, [action] { action(); });
        return act;
    };

    addActionRow(L10n::ui(QStringLiteral("导入漫画 / 小说…")), QStringLiteral("Ctrl+O"),
                 [this] { triggerImportShortcut(); });
    const bool privacyOn = m_settings && m_settings->privacyMode();
    addActionRow(privacyOn ? L10n::ui(QStringLiteral("关闭隐私模式")) : L10n::ui(QStringLiteral("开启隐私模式")),
                 QStringLiteral("Ctrl+Shift+P"), [this] { togglePrivacyShortcut(); });

    menu.addSeparator();
    addActionRow(L10n::ui(QStringLiteral("新手引导…")), QString(),
                 [this] { HelpDialogs::showOnboarding(window(), m_settings); });
    addActionRow(L10n::ui(QStringLiteral("快捷键一览…")), QString(),
                 [this] { HelpDialogs::showShortcutHelp(window()); });
    addActionRow(L10n::ui(QStringLiteral("关于墨卷")), QString(), [this] {
        PaperDialog::information(window(), L10n::ui(QStringLiteral("关于墨卷")),
                                 L10n::ui(QStringLiteral("墨卷 · 本地漫画与小说阅读器\n版本 0.1\n\n所有书籍、封面、进度与阅读记录都保存在本机书库。\n界面基于 Qt 6 Widgets。")));
    });
    menu.exec(globalPos);
}

void AppShell::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        for (const QUrl &u : event->mimeData()->urls()) {
            if (u.isLocalFile() && !u.toLocalFile().isEmpty()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QWidget::dragEnterEvent(event);
}

void AppShell::dropEvent(QDropEvent *event)
{
    if (!event->mimeData() || !event->mimeData()->hasUrls()) {
        QWidget::dropEvent(event);
        return;
    }
    QStringList paths;
    for (const QUrl &u : event->mimeData()->urls()) {
        if (!u.isLocalFile())
            continue;
        const QString p = QDir::cleanPath(u.toLocalFile());
        if (!p.isEmpty() && !paths.contains(p))
            paths.append(p);
    }
    if (paths.isEmpty()) {
        QWidget::dropEvent(event);
        return;
    }
    event->acceptProposedAction();
    if (paths.size() == 1 && QFileInfo(paths.first()).isDir())
        promptFolderImport(paths.first());
    else
        startImport(paths);
}

void AppShell::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);

    const int rightWidth = qMax(0, width() - SideBar::kWidth);
    m_sideBar->setGeometry(0, 0, SideBar::kWidth, height());
    m_stack->setGeometry(SideBar::kWidth, 0, rightWidth, height());
    m_topBar->setGeometry(SideBar::kWidth, TitleBar::kHeight, rightWidth, TopBar::kHeight);
    m_topBar->raise();
    positionToast();

    emit contentScrolled();   // 尺寸变了，标题栏 / 工具栏的毛玻璃快照要重抓
}

void AppShell::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    // 外壳本身不画底色：纸白由 FramelessWindow 的圆角卡片统一绘制
}
