#include "ReadingWindow.h"

#include "CornerPath.h"
#include "Theme.h"
#include "app/AppSettings.h"
#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/ReadingDao.h"
#include "reading/ReaderMath.h"

#include <QAbstractTextDocumentLayout>
#include <QCloseEvent>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QWheelEvent>
#include <QWindow>
#include <QtMath>

#include <cmath>

namespace {

constexpr int kShadowMargin = 18;      // 四周留给自绘阴影的透明边距（逻辑像素，与主窗口一致）
constexpr int kCornerRadius = 10;
constexpr int kTopChromeH = 56;        // 浮层顶条（含底部渐隐余量）
constexpr int kBottomChromeH = 64;     // 浮层底条
constexpr int kChromeHideMs = 2600;    // 鼠标静止多久后浮层自动隐藏
// 画面不再留四周白边（上下 / 左右都贴满窗口）；双页与卷轴的页间距（中间缝隙）由设置面板控制，默认 0
constexpr int kGapPresets[4] = {0, 8, 16, 24};
constexpr double kMinZoom = 0.4;
constexpr double kMaxZoom = 4.0;
constexpr int kTocHeaderH = 64;
constexpr double kTocRowH = 44.0;
constexpr double kTocWidth = 320.0;
constexpr double kNovelTopPad = 64.0;
constexpr double kNovelBottomPad = 66.0;

// Segoe MDL2 Assets 字符码（窗口按钮 / 浮层图标）
const QString kGlyphMin = QStringLiteral("\uE921");
const QString kGlyphMax = QStringLiteral("\uE922");
const QString kGlyphRestore = QStringLiteral("\uE923");
const QString kGlyphClose = QStringLiteral("\uE8BB");
const QString kGlyphSettings = QStringLiteral("\uE713");
const QString kGlyphList = QStringLiteral("\uE8FD");

void drawGlyph(QPainter &p, const QRectF &rect, const QString &glyph, const QColor &color, int pixelSize)
{
    QFont f(QStringLiteral("Segoe MDL2 Assets"));
    f.setPixelSize(pixelSize);
    p.save();
    p.setFont(f);
    p.setPen(color);
    p.drawText(rect, Qt::AlignCenter, glyph);
    p.restore();
}

QFont uiFont(int px, bool demi = false)
{
    QFont f(QStringLiteral("Microsoft YaHei UI"));
    f.setPixelSize(px);
    if (demi)
        f.setWeight(QFont::DemiBold);
    return f;
}

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

/** 3×3 盒式模糊：只在小图上跑，用来生成低分辨率阴影（做法同 FramelessWindow） */
QImage boxBlur3(const QImage &src)
{
    const int w = src.width();
    const int h = src.height();
    QImage dst(src.size(), src.format());
    for (int y = 0; y < h; ++y) {
        const QRgb *rows[3] = {
            reinterpret_cast<const QRgb *>(src.constScanLine(qMax(0, y - 1))),
            reinterpret_cast<const QRgb *>(src.constScanLine(y)),
            reinterpret_cast<const QRgb *>(src.constScanLine(qMin(h - 1, y + 1))),
        };
        QRgb *out = reinterpret_cast<QRgb *>(dst.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int r = 0, g = 0, b = 0, a = 0;
            for (int dy = 0; dy < 3; ++dy) {
                const QRgb *row = rows[dy];
                for (int dx = -1; dx <= 1; ++dx) {
                    const QRgb px = row[qBound(0, x + dx, w - 1)];
                    r += qRed(px);
                    g += qGreen(px);
                    b += qBlue(px);
                    a += qAlpha(px);
                }
            }
            out[x] = qRgba(r / 9, g / 9, b / 9, a / 9);
        }
    }
    return dst;
}

Qt::CursorShape cursorForEdges(Qt::Edges e)
{
    const bool l = e.testFlag(Qt::LeftEdge), r = e.testFlag(Qt::RightEdge);
    const bool t = e.testFlag(Qt::TopEdge), b = e.testFlag(Qt::BottomEdge);
    if ((l && t) || (r && b))
        return Qt::SizeFDiagCursor;
    if ((r && t) || (l && b))
        return Qt::SizeBDiagCursor;
    if (l || r)
        return Qt::SizeHorCursor;
    if (t || b)
        return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}

void drawBrokenPage(QPainter &p, const QRectF &rect, int page, const QColor &fg, const QColor &muted)
{
    p.save();
    QPainterPath path;
    path.addRoundedRect(rect, 6, 6);
    p.fillPath(path, QColor(fg.red(), fg.green(), fg.blue(), 22));
    p.setPen(muted);
    p.setFont(uiFont(12));
    p.drawText(rect, Qt::AlignCenter, QStringLiteral("第 %1 页无法显示").arg(page + 1));
    p.restore();
}

} // namespace

ReadingWindow::ReadingWindow(Database *database, AppSettings *settings, QWidget *parent)
    : QWidget(parent)
    , m_database(database)
    , m_settings(settings)
{
    setWindowTitle(QStringLiteral("墨卷阅读"));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint
                   | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMinimumSize(880 + 2 * kShadowMargin, 560 + 2 * kShadowMargin);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(500);
    connect(m_saveTimer, &QTimer::timeout, this, &ReadingWindow::saveProgressNow);

    // 浮层自动隐藏：到点后如果设置面板没开就收起
    m_chromeTimer = new QTimer(this);
    m_chromeTimer->setSingleShot(true);
    m_chromeTimer->setInterval(kChromeHideMs);
    connect(m_chromeTimer, &QTimer::timeout, this, &ReadingWindow::hideChrome);

    // 阅读时长：窗口处于激活状态（没最小化、没被别的程序挡在后面）时每秒 +1
    m_tickTimer = new QTimer(this);
    m_tickTimer->setInterval(1000);
    connect(m_tickTimer, &QTimer::timeout, this, [this] {
        if (isVisible() && isActiveWindow() && !isMinimized())
            ++m_sessionSeconds;
    });
    m_tickTimer->start();
    m_openedAt.start();
}

ReadingWindow::~ReadingWindow() = default;

// =====================================================================
// 数据载入
// =====================================================================

std::pair<int, int> ReadingWindow::comicSpread(int page) const
{
    if (!m_isComic || m_comic.episodeCount() <= 0)
        return {page, -1};
    const int ep = m_comic.episodeOfPage(page);
    if (ep < 0)
        return {page, -1};
    const int start = m_comic.firstPageOfEpisode(ep);
    const int count = m_comic.episodePageCount(ep);
    const auto sp = ReaderMath::spreadForPage(page - start, count, true);
    return {start + sp.first, sp.second >= 0 ? start + sp.second : -1};
}

int ReadingWindow::comicEpisodeStart(int episode) const
{
    return m_comic.firstPageOfEpisode(episode);
}

int ReadingWindow::comicEpisodeCount(int episode) const
{
    return m_comic.episodePageCount(episode);
}

bool ReadingWindow::loadBook(qint64 bookId, QString *error)
{
    return loadBook(bookId, -1, error);
}

bool ReadingWindow::loadBook(qint64 bookId, qint64 startFileId, QString *error)
{
    auto fail = [this, error](const QString &msg) {
        m_error = msg;
        m_ready = false;
        setErr(error, msg);
        return false;
    };
    if (!m_database || !m_database->isOpen())
        return fail(QStringLiteral("书库数据库未打开"));

    const std::optional<Book> book = BookDao(*m_database).findById(bookId);
    if (!book)
        return fail(QStringLiteral("找不到这本书（可能已被移出书库）"));

    const QList<BookFile> files = FileDao(*m_database).listByBook(bookId);
    const bool isComicBook = (book->type == BookType::Comic);
    QList<BookFile> comicFiles;
    if (isComicBook) {
        for (const BookFile &f : files) {
            if (f.status == FileStatus::Ok)
                comicFiles.append(f);
        }
        if (comicFiles.isEmpty() && !files.isEmpty())
            comicFiles.append(files.first());
    }
    std::optional<BookFile> readable;
    if (!isComicBook) {
        for (const BookFile &f : files) {
            if (f.status == FileStatus::Ok) {
                readable = f;
                break;
            }
        }
        if (!readable && !files.isEmpty())
            readable = files.first();
    }
    if (isComicBook ? comicFiles.isEmpty() : !readable)
        return fail(QStringLiteral("这本书没有可读取的文件记录"));
    if (!isComicBook && (readable->path.trimmed().isEmpty() || !QFileInfo::exists(readable->path)))
        return fail(QStringLiteral("文件丢失（丢失前的存储位置：%1）。请到简介页点「重新检测」或「更改存储位置…」")
                    .arg(readable->path.trimmed().isEmpty() ? QStringLiteral("（空）")
                                                            : QDir::toNativeSeparators(readable->path)));
    if (isComicBook) {
        bool anyExists = false;
        for (const BookFile &f : comicFiles) {
            if (!f.path.trimmed().isEmpty() && QFileInfo::exists(f.path)) {
                anyExists = true;
                break;
            }
        }
        if (!anyExists) {
            const BookFile &first = comicFiles.first();
            return fail(QStringLiteral("文件丢失（丢失前的存储位置：%1）。请到简介页点「重新检测」或「更改存储位置…」")
                        .arg(first.path.trimmed().isEmpty() ? QStringLiteral("（空）")
                                                            : QDir::toNativeSeparators(first.path)));
        }
    }

    const QList<Chapter> chapters = ChapterDao(*m_database).listByBook(bookId);

    m_book = *book;
    m_bookId = bookId;
    m_fileId = isComicBook ? comicFiles.first().id : readable->id;
    m_chapters = chapters;
    m_isComic = isComicBook;
    m_error.clear();

    const QString zipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
    QString openErr;
    if (m_isComic) {
        if (!m_comic.open(comicFiles, zipEncoding, &openErr))
            return fail(openErr);
        m_fileId = m_comic.fileIdOfPage(0);
    } else {
        if (!m_novel.open(*readable, &openErr))
            return fail(openErr);
    }

    // ---- 偏好 ----
    // 漫画阅读模式：优先用这本书自己的记忆（book_comic_modes），没有记录再用全局默认值
    QString modeStr;
    if (m_isComic && m_database && m_database->isOpen())
        modeStr = ReadingDao(*m_database).comicModeFor(bookId);
    if (modeStr.isEmpty() && m_settings)
        modeStr = m_settings->readingMode();
    if (modeStr.isEmpty())
        modeStr = QStringLiteral("single");
    m_comicMode = modeStr == QLatin1String("double") ? ComicMode::Double
            : modeStr == QLatin1String("scroll") ? ComicMode::Scroll : ComicMode::Single;
    m_pageGap = m_settings ? qBound(AppSettings::kMinComicPageGap, m_settings->comicPageGap(),
                                    AppSettings::kMaxComicPageGap) : 0;
    m_zoom = 1.0;
    m_pan = QPointF();
    m_scrollPanX = 0.0;
    m_scrollY = 0.0;
    m_wheelAccum = 0;
    m_scrollMetricsDirty = true;
    m_pageSizes.clear();
    m_scrollTops.clear();
    m_scrollHeights.clear();
    m_scrollTotalH = 0.0;
    m_scrollDisplayW = 0.0;
    m_images.clear();
    m_imageOrder.clear();
    m_failedPages.clear();
    invalidateScaledCache();

    m_novelFontPx = m_settings ? m_settings->novelFontSize() : 18;
    m_novelLineHeight = m_settings ? m_settings->novelLineHeight() : 1.8;
    const QString themeStr = m_settings ? m_settings->novelTheme() : QStringLiteral("paper");
    m_novelTheme = themeStr == QLatin1String("sepia") ? NovelTheme::Sepia
            : themeStr == QLatin1String("night") ? NovelTheme::Night : NovelTheme::Paper;
    m_doc.reset();
    m_docDirty = true;
    m_docMaxScroll = 0.0;
    m_docTextW = 0.0;
    m_chapter = 0;
    m_tocScroll = 0;
    m_tocOpen = false;
    m_settingsOpen = false;
    m_chromeVisible = true;      // 刚打开先亮一下浮层，2.6 秒后自己收起来
    m_hoverKind = HitKind::None;
    m_hoverArg = -1;
    m_pressedKind = HitKind::None;
    m_pressedArg = -1;

    // ---- 恢复上次进度 ----
    const std::optional<ReadingProgress> saved = ReadingDao(*m_database).progressFor(bookId);
    double novelPos = 0.0;
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        int page = 0;
        auto episodeByFile = [this](qint64 fileId) {
            for (int ep = 0; ep < m_comic.episodeCount(); ++ep) {
                if (m_comic.fileIdOfEpisode(ep) == fileId)
                    return ep;
            }
            return -1;
        };
        if (startFileId > 0 && pc > 0) {
            // 双击某一集进入：忽略上次进度，直接从这一集第一页开始
            const int targetEp = episodeByFile(startFileId);
            if (targetEp >= 0)
                page = qBound(0, m_comic.firstPageOfEpisode(targetEp), pc - 1);
            else if (saved)
                page = qBound(0, saved->pageIndex, pc - 1);
        } else if (saved && pc > 0) {
            const int savedEp = saved->fileId > 0 ? episodeByFile(saved->fileId) : -1;
            if (savedEp >= 0) {
                const int start = m_comic.firstPageOfEpisode(savedEp);
                const int count = m_comic.episodePageCount(savedEp);
                int local = saved->pageIndex;
                // 旧版本把整本合集拼成连续页序保存：pageCount 等于整本总页数时，pageIndex 是全书页号
                if (saved->pageCount == pc && pc != count)
                    local = saved->pageIndex - start;
                page = qBound(0, start + qBound(0, local, qMax(0, count - 1)), pc - 1);
            } else {
                page = qBound(0, saved->pageIndex, pc - 1);
            }
        }
        if (m_comicMode == ComicMode::Double && pc > 0)
            page = comicSpread(page).first;
        m_pageIndex = page;
    } else {
        const int cc = m_novel.chapterCount();
        if (saved && cc > 0) {
            m_chapter = qBound(0, saved->chapterIndex, cc - 1);
            novelPos = qBound(0.0, saved->position, 1.0);
        }
    }

    m_ready = true;
    setWindowTitle(QStringLiteral("《%1》 · 墨卷阅读").arg(m_book.title));
    updateCardGeometry();
    relayout();

    if (m_isComic) {
        if (m_comicMode == ComicMode::Scroll) {
            ensureScrollMetrics();
            centerScrollOnPage(m_pageIndex);
        }
        schedulePreload();
    } else {
        rebuildNovelDoc(false);
        m_scrollY = qBound(0.0, novelPos * m_docMaxScroll, m_docMaxScroll);
    }
    rebuildHits();
    update();
    if (m_chromeTimer)
        m_chromeTimer->start();
    return true;
}

bool ReadingWindow::jumpToFile(qint64 fileId)
{
    if (!m_isComic || !m_ready || fileId <= 0)
        return false;
    for (int ep = 0; ep < m_comic.episodeCount(); ++ep) {
        if (m_comic.fileIdOfEpisode(ep) == fileId) {
            setComicPage(m_comic.firstPageOfEpisode(ep), true);
            return true;
        }
    }
    return false;
}

// =====================================================================
// 窗口外观 / 布局
// =====================================================================

bool ReadingWindow::windowZoomed() const
{
    return isMaximized() || isFullScreen();
}

void ReadingWindow::updateCardGeometry()
{
    const qreal dpr = devicePixelRatioF();
    const bool zoomed = windowZoomed();

    int left = kShadowMargin, top = kShadowMargin, right = kShadowMargin, bottom = kShadowMargin;
    if (zoomed) {
        left = top = right = bottom = 0;
    } else if (const QScreen *scr = screen()) {
        const QRect avail = scr->availableGeometry();
        const QRect g = geometry();
        if (qAbs(g.left() - avail.left()) <= 1)     left = 0;
        if (qAbs(avail.right() - g.right()) <= 1)   right = 0;
        if (qAbs(g.top() - avail.top()) <= 1)       top = 0;
        if (qAbs(avail.bottom() - g.bottom()) <= 1) bottom = 0;
    }

    const QRect card(left, top, qMax(0, width() - left - right), qMax(0, height() - top - bottom));
    const qreal r = zoomed ? 0.0 : qreal(kCornerRadius);
    const qreal rTL = (left > 0 && top > 0) ? r : 0.0;
    const qreal rTR = (right > 0 && top > 0) ? r : 0.0;
    const qreal rBR = (right > 0 && bottom > 0) ? r : 0.0;
    const qreal rBL = (left > 0 && bottom > 0) ? r : 0.0;

    if (card == m_cardRect.toRect() && rTL == m_rTL && rTR == m_rTR && rBR == m_rBR && rBL == m_rBL
        && m_shadowDpr == dpr)
        return;

    m_cardRect = QRectF(card);
    m_rTL = rTL;
    m_rTR = rTR;
    m_rBR = rBR;
    m_rBL = rBL;
    rebuildShadow();
    m_shadowDpr = dpr;
}

void ReadingWindow::rebuildShadow()
{
    if (m_cardRect.isEmpty() || m_cardRect == QRectF(rect())) {
        m_shadow = QPixmap();
        return;
    }
    const qreal dpr = devicePixelRatioF();
    const qreal factor = qMax<qreal>(2.0, 5.0 * dpr);
    const QSize smallSize(qMax(1, qRound(width() * dpr / factor)),
                          qMax(1, qRound(height() * dpr / factor)));
    const qreal scale = qreal(smallSize.width()) / qMax(1, width());

    QImage img(smallSize, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(28, 22, 12, 135));
        p.scale(scale, scale);
        p.drawPath(roundedPath(QRectF(m_cardRect).translated(0.0, 2.0), m_rTL, m_rTR, m_rBR, m_rBL));
    }
    img = boxBlur3(img);
    img = boxBlur3(img);
    img = boxBlur3(img);
    m_shadow = QPixmap::fromImage(img);
    m_shadow.setDevicePixelRatio(1.0);
}

void ReadingWindow::relayout()
{
    updateCardGeometry();
    if (m_cardRect.isEmpty())
        return;

    m_stageRect = m_cardRect;      // 画面铺满整张卡片，不再被顶栏底栏夹在中间
    m_topBarRect = QRectF(m_cardRect.left(), m_cardRect.top(), m_cardRect.width(), kTopChromeH);
    m_bottomBarRect = QRectF(m_cardRect.left(), m_cardRect.bottom() + 1.0 - kBottomChromeH,
                             m_cardRect.width(), kBottomChromeH);
    m_tocRect = QRectF(m_cardRect.left(), m_cardRect.top(),
                       qMin<qreal>(kTocWidth, m_cardRect.width() * 0.46), m_cardRect.height());

    m_scrollMetricsDirty = true;
    if (m_stageRect.size() != m_lastCacheStageSize) {
        m_lastCacheStageSize = m_stageRect.size();
        invalidateScaledCache();
    }
    if (m_ready && m_isComic && m_comicMode != ComicMode::Scroll)
        clampPan();
    rebuildHits();
}

const ReadingWindow::Hit *ReadingWindow::hitAt(const QPointF &pos) const
{
    for (int i = m_hits.size() - 1; i >= 0; --i) {
        if (m_hits.at(i).rect.contains(pos))
            return &m_hits.at(i);
    }
    return nullptr;
}

Qt::Edges ReadingWindow::edgesAt(const QPointF &pos) const
{
    if (windowZoomed() || m_cardRect.isEmpty())
        return Qt::Edges();
    constexpr double kEdge = 6.0;
    const QRectF r = m_cardRect;
    if (pos.x() < r.left() - 1 || pos.x() > r.right() + 1
        || pos.y() < r.top() - 1 || pos.y() > r.bottom() + 1)
        return Qt::Edges();
    Qt::Edges e;
    if (pos.x() <= r.left() + kEdge) e |= Qt::LeftEdge;
    if (pos.x() >= r.right() - kEdge) e |= Qt::RightEdge;
    if (pos.y() <= r.top() + kEdge) e |= Qt::TopEdge;
    if (pos.y() >= r.bottom() - kEdge) e |= Qt::BottomEdge;
    return e;
}

void ReadingWindow::rebuildHits()
{
    m_hits.clear();
    m_progressRect = QRectF();
    m_progressHitRect = QRectF();
    m_panelRect = QRectF();
    if (m_cardRect.isEmpty())
        return;

    // 目录打开时：只有目录行可点，其余点击由 mousePress 处理（点抽屉外面就关目录）
    if (m_ready && !m_isComic && m_tocOpen) {
        const QRectF list = tocListRect();
        const int n = m_novel.chapterCount();
        const int firstRow = qMax(0, int((m_tocScroll - 6) / kTocRowH));
        for (int i = firstRow; i < n; ++i) {
            const double y = list.top() + 6.0 + i * kTocRowH - m_tocScroll;
            if (y > list.bottom())
                break;
            m_hits.append({QRectF(m_tocRect.left() + 12.0, y, m_tocRect.width() - 30.0, kTocRowH - 6.0),
                           HitKind::TocRow, i});
        }
        return;
    }

    // 浮层没露出来时没有任何可点的命中区：点击全交给舞台（翻页 / 点中间唤出浮层）
    if (!m_ready || !m_chromeVisible)
        return;

    // ---- 顶条右侧：关闭 / 最大化 / 最小化（36×36）----
    // 顶条内容视觉高度 46px，按钮居中在顶条中线上
    const qreal topY = m_cardRect.top() + (46.0 - 36.0) / 2.0;
    qreal x = m_cardRect.right() - 10.0;
    auto addWin = [&](HitKind k) {
        x -= 36.0;
        m_hits.append({QRectF(x, topY, 36.0, 46.0 - (46.0 - 36.0)), k, -1});
    };
    addWin(HitKind::Close);
    addWin(HitKind::Maximize);
    addWin(HitKind::Minimize);

    // ---- 底条：页码 / 章节 · 进度条 · 右侧按钮 ----
    // 底条中心线：漫画渐变条 64px；小说实底条 54px，各自取其垂直中心
    const qreal barH = m_isComic ? 64.0 : 54.0;
    const qreal cy = m_cardRect.bottom() + 1.0 - barH / 2.0;
    const qreal btnY = cy - 18.0;
    qreal right = m_cardRect.right() - 16.0;

    if (m_isComic) {
        right -= 36.0;
        m_hits.append({QRectF(right, btnY, 36.0, 36.0), HitKind::Settings, -1});
    } else {
        right -= 36.0;
        m_hits.append({QRectF(right, btnY, 36.0, 36.0), HitKind::Settings, -1});
        right -= 6.0 + 36.0;
        m_hits.append({QRectF(right, btnY, 36.0, 36.0), HitKind::Toc, -1});
    }

    // 进度条：左侧给两行信息（页码 + 模式 / 章节名）留位置
    const qreal leftReserve = m_isComic ? 140.0 : 212.0;
    const qreal sx = m_cardRect.left() + leftReserve;
    const qreal sw = qMax(60.0, right - 14.0 - sx);
    m_progressRect = QRectF(sx, cy - 2.0, sw, 4.0);
    m_progressHitRect = QRectF(sx - 6.0, cy - 16.0, sw + 12.0, 32.0);
    m_hits.append({m_progressHitRect, HitKind::ProgressTrack, -1});

    // ---- 设置面板（贴在底条右上方）----
    if (m_settingsOpen) {
        const double pw = m_isComic ? 290.0 : 330.0;
        const double ph = m_isComic ? 146.0 : 152.0;
        m_panelRect = QRectF(m_cardRect.right() - 16.0 - pw, m_bottomBarRect.top() - 6.0 - ph, pw, ph);
        const double cx = m_panelRect.left() + 16.0 + 52.0;
        auto rowY = [this](int i) { return m_panelRect.top() + 16.0 + i * 42.0; };
        const double bh = 30.0;
        if (m_isComic) {
            m_hits.append({QRectF(cx, rowY(0), 58.0, bh), HitKind::ModeSingle, -1});
            m_hits.append({QRectF(cx + 62.0, rowY(0), 58.0, bh), HitKind::ModeDouble, -1});
            m_hits.append({QRectF(cx + 124.0, rowY(0), 58.0, bh), HitKind::ModeScroll, -1});
            m_hits.append({QRectF(cx, rowY(1), 30.0, bh), HitKind::ZoomOut, -1});
            m_hits.append({QRectF(cx + 34.0, rowY(1), 56.0, bh), HitKind::ZoomReset, -1});
            m_hits.append({QRectF(cx + 94.0, rowY(1), 30.0, bh), HitKind::ZoomIn, -1});
            for (int i = 0; i < 4; ++i)
                m_hits.append({QRectF(cx + i * 50.0, rowY(2), 44.0, bh), HitKind::PageGap, i});
        } else {
            m_hits.append({QRectF(cx, rowY(0), 30.0, bh), HitKind::FontDown, -1});
            m_hits.append({QRectF(cx + 68.0, rowY(0), 30.0, bh), HitKind::FontUp, -1});
            m_hits.append({QRectF(cx, rowY(1), 54.0, bh), HitKind::LineHeight, 0});
            m_hits.append({QRectF(cx + 58.0, rowY(1), 54.0, bh), HitKind::LineHeight, 1});
            m_hits.append({QRectF(cx + 116.0, rowY(1), 54.0, bh), HitKind::LineHeight, 2});
            m_hits.append({QRectF(cx, rowY(2), 74.0, bh), HitKind::ThemePaper, -1});
            m_hits.append({QRectF(cx + 80.0, rowY(2), 74.0, bh), HitKind::ThemeSepia, -1});
            m_hits.append({QRectF(cx + 160.0, rowY(2), 74.0, bh), HitKind::ThemeNight, -1});
        }
    }
}

ReadingWindow::Palette ReadingWindow::palette() const
{
    Palette c;
    // 纸白 + 墨色 + 赭石（应用默认外观；小说纸白主题的浮层也是这套）
    c.barBg = Theme::kCard;
    c.barLine = Theme::kHairline;
    c.barText = Theme::kInk;
    c.barMuted = Theme::kMuted;
    c.barHover = QColor(28, 26, 21, 16);
    c.accent = Theme::kAccent;
    c.accentSoft = Theme::kAccentSoft;
    c.accentSoftLine = QColor(0xe0, 0xc9, 0xae);
    c.accentText = QColor(0x86, 0x51, 0x27);
    c.stageBg = QColor(0x2b, 0x27, 0x23);     // 漫画舞台：暖调墨色
    c.stageText = QColor(0xf0, 0xec, 0xe2);
    c.stageMuted = QColor(0xa3, 0x9b, 0x8c);
    c.track = Theme::kHairline;
    c.trackFill = Theme::kAccent;
    c.chromeSolid = true;
    c.chromeFg = c.barText;
    c.chromeMuted = c.barMuted;
    c.chromeHover = c.barHover;
    c.chromeTrack = c.track;
    c.chromeFill = c.trackFill;
    c.panelBg = c.barBg;
    c.panelBorder = c.barLine;

    if (m_ready && !m_isComic) {
        if (m_novelTheme == NovelTheme::Sepia) {
            c.barBg = QColor(0xf8, 0xf1, 0xe1);
            c.barLine = QColor(0xe4, 0xd6, 0xb8);
            c.barText = QColor(0x3a, 0x2c, 0x1a);
            c.barMuted = QColor(0x8f, 0x7b, 0x5c);
            c.barHover = QColor(58, 44, 26, 16);
            c.accentSoft = QColor(0xed, 0xdc, 0xbc);
            c.accentSoftLine = QColor(0xd9, 0xc1, 0x98);
            c.accentText = QColor(0x7a, 0x4a, 0x22);
            c.stageBg = QColor(0xf0, 0xe2, 0xc4);
            c.stageText = QColor(0x43, 0x33, 0x1f);
            c.stageMuted = QColor(0x9a, 0x86, 0x67);
            c.track = QColor(0xe0, 0xd0, 0xae);
        } else if (m_novelTheme == NovelTheme::Night) {
            c.barBg = QColor(0x26, 0x23, 0x20);
            c.barLine = QColor(0x3a, 0x36, 0x2f);
            c.barText = QColor(0xdd, 0xd5, 0xc5);
            c.barMuted = QColor(0x8a, 0x83, 0x75);
            c.barHover = QColor(255, 255, 255, 20);
            c.accent = QColor(0xc0, 0x8a, 0x55);
            c.accentSoft = QColor(0x3d, 0x31, 0x25);
            c.accentSoftLine = QColor(0x5c, 0x44, 0x2e);
            c.accentText = QColor(0xe0, 0xb3, 0x85);
            c.stageBg = QColor(0x1e, 0x1c, 0x19);
            c.stageText = QColor(0xc8, 0xbf, 0xae);
            c.stageMuted = QColor(0x7d, 0x76, 0x6a);
            c.track = QColor(0x3a, 0x36, 0x2f);
            c.trackFill = QColor(0xc0, 0x8a, 0x55);
        } else {
            c.stageBg = QColor(0xf4, 0xf0, 0xe6);
            c.stageText = QColor(0x26, 0x23, 0x1d);
            c.stageMuted = QColor(0x8c, 0x85, 0x78);
        }
        // 小说的浮层用当前主题的实底条
        c.chromeFg = c.barText;
        c.chromeMuted = c.barMuted;
        c.chromeHover = c.barHover;
        c.chromeTrack = c.track;
        c.chromeFill = c.trackFill;
        c.panelBg = c.barBg;
        c.panelBorder = c.barLine;
        return c;
    }

    // 漫画的浮层：压在画面上的暖黑渐变 + 米白字 + 暖深色面板
    c.chromeSolid = false;
    c.chromeFg = QColor(0xf2, 0xee, 0xe5);
    c.chromeMuted = QColor(0xb9, 0xb1, 0xa2);
    c.chromeHover = QColor(255, 255, 255, 26);
    c.chromeTrack = QColor(255, 255, 255, 60);
    c.chromeFill = QColor(0xf2, 0xee, 0xe5);
    c.panelBg = QColor(0x2a, 0x27, 0x24);
    c.panelBorder = QColor(255, 255, 255, 36);
    c.barText = c.chromeFg;
    c.barMuted = c.chromeMuted;
    c.barHover = c.chromeHover;
    c.barLine = QColor(255, 255, 255, 30);
    c.accentSoft = QColor(240, 228, 213, 30);
    c.accentSoftLine = QColor(240, 228, 213, 80);
    c.accentText = QColor(0xf0, 0xe4, 0xd5);
    return c;
}

// =====================================================================
// 绘制：事件入口
// =====================================================================

void ReadingWindow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (m_cardRect.isEmpty())
        return;

    rebuildHits();   // 命中区与当前状态保持一致（下面画控件也直接遍历它）

    const Palette pal = palette();
    if (!m_shadow.isNull())
        p.drawPixmap(rect(), m_shadow);

    const QPainterPath card = roundedPath(QRectF(m_cardRect), m_rTL, m_rTR, m_rBR, m_rBL);
    p.fillPath(card, pal.barBg);
    p.save();
    p.setClipPath(card);

    if (!m_ready) {
        paintError(p, pal);
    } else if (m_isComic) {
        p.fillRect(m_stageRect, pal.stageBg);
        paintComic(p, pal);
    } else {
        p.fillRect(m_stageRect, pal.stageBg);
        paintNovel(p, pal);
    }
    paintChrome(p, pal);
    p.restore();
}

void ReadingWindow::paintError(QPainter &p, const Palette &pal)
{
    p.fillRect(m_stageRect, Theme::kPaper);
    p.setPen(pal.barText);
    p.setFont(uiFont(18, true));
    p.drawText(m_stageRect.adjusted(0, -20, 0, -20), Qt::AlignCenter, QStringLiteral("打不开这本书"));
    p.setPen(pal.barMuted);
    p.setFont(uiFont(12));
    p.drawText(m_stageRect.adjusted(40, 30, -40, 30), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
               m_error.isEmpty() ? QStringLiteral("没有可显示的内容") : m_error);
}

QString ReadingWindow::bottomInfoText() const
{
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        const int cur = qBound(0, m_pageIndex, qMax(0, pc - 1));
        const int ep = m_comic.episodeOfPage(cur);
        const int start = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
        const int cnt = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);
        const int local = cur - start;
        if (m_comicMode == ComicMode::Double) {
            const auto sp = ReaderMath::spreadForPage(local, cnt, true);
            return sp.second >= 0 ? QStringLiteral("%1–%2 / %3").arg(sp.first + 1).arg(sp.second + 1).arg(cnt)
                                  : QStringLiteral("%1 / %2").arg(sp.first + 1).arg(cnt);
        }
        if (m_comicMode == ComicMode::Scroll)
            return QStringLiteral("%1 / %2 · 卷轴").arg(local + 1).arg(cnt);
        return QStringLiteral("%1 / %2").arg(local + 1).arg(cnt);
    }
    return QStringLiteral("第 %1 / %2 章").arg(m_chapter + 1).arg(m_novel.chapterCount());
}

void ReadingWindow::drawSegChip(QPainter &p, const QRectF &rect, const QString &text, bool active, bool hover,
                                bool pressed, bool enabled, const Palette &pal) const
{
    p.save();
    QColor bg = Qt::transparent;
    QColor border = Qt::transparent;
    QColor fg = enabled ? pal.barMuted : QColor(pal.barMuted.red(), pal.barMuted.green(), pal.barMuted.blue(), 100);
    if (active) {
        bg = pal.accentSoft;
        border = pal.accentSoftLine;
        fg = pal.accentText;
    }
    if (enabled) {
        if (hover) {
            if (active) {
                bg = QColor(pal.accentSoft.red(), pal.accentSoft.green(), pal.accentSoft.blue(),
                            qMin(255, pal.accentSoft.alpha() + 26));
            } else {
                bg = pal.barHover;
                fg = pal.barText;
            }
        }
        if (pressed)
            bg = active ? QColor(pal.accentSoft.red(), pal.accentSoft.green(), pal.accentSoft.blue(),
                                 qMin(255, pal.accentSoft.alpha() + 48))
                        : pal.barHover;
    }
    const QRectF rr = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath path;
    path.addRoundedRect(rr, 7, 7);
    if (bg.alpha() > 0)
        p.fillPath(path, bg);
    if (border.alpha() > 0) {
        p.setPen(QPen(border, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    p.setFont(uiFont(12, active));
    p.setPen(fg);
    p.drawText(rect, Qt::AlignCenter, text);
    p.restore();
}

void ReadingWindow::drawThemeChip(QPainter &p, const QRectF &rect, const QString &text, const QColor &swatch,
                                  bool active, bool hover, bool pressed, const Palette &pal) const
{
    p.save();
    QColor bg = Qt::transparent;
    QColor border = Qt::transparent;
    QColor fg = pal.barMuted;
    if (active) {
        bg = pal.accentSoft;
        border = pal.accentSoftLine;
        fg = pal.accentText;
    }
    if (hover) {
        if (active) {
            bg = QColor(pal.accentSoft.red(), pal.accentSoft.green(), pal.accentSoft.blue(),
                        qMin(255, pal.accentSoft.alpha() + 26));
        } else {
            bg = pal.barHover;
            fg = pal.barText;
        }
    }
    if (pressed)
        bg = pal.barHover;
    const QRectF rr = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath path;
    path.addRoundedRect(rr, 7, 7);
    if (bg.alpha() > 0)
        p.fillPath(path, bg);
    if (border.alpha() > 0) {
        p.setPen(QPen(border, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    // 主题色圆点
    p.setPen(QPen(QColor(140, 128, 112, 140), 1.0));
    p.setBrush(swatch);
    p.drawEllipse(QPointF(rect.left() + 16.0, rect.center().y()), 6.0, 6.0);
    p.setFont(uiFont(12, active));
    p.setPen(fg);
    p.drawText(QRectF(rect.left() + 28.0, rect.top(), rect.width() - 30.0, rect.height()),
               Qt::AlignVCenter | Qt::AlignLeft, text);
    p.restore();
}

void ReadingWindow::drawIconButton(QPainter &p, const QRectF &rect, HitKind kind, bool hover, bool pressed,
                                   const Palette &pal) const
{
    p.save();
    const qreal hoverR = qMin(rect.width(), rect.height()) / 2.0;
    const bool isClose = (kind == HitKind::Close);
    if (isClose && hover) {
        QPainterPath rp;
        rp.addRoundedRect(rect, hoverR, hoverR);
        p.fillPath(rp, pressed ? QColor(0xa8, 0x39, 0x30) : QColor(0xc4, 0x45, 0x3a));
    } else if (hover) {
        QPainterPath rp;
        rp.addRoundedRect(rect, hoverR, hoverR);
        const QColor hb = pal.chromeHover;
        p.fillPath(rp, pressed ? QColor(hb.red(), hb.green(), hb.blue(), qMin(255, hb.alpha() + 26)) : hb);
    }
    const QColor fg = (isClose && hover) ? QColor(Qt::white) : pal.chromeFg;
    switch (kind) {
    case HitKind::Minimize:
        drawGlyph(p, rect, kGlyphMin, fg, 11);
        break;
    case HitKind::Maximize:
        drawGlyph(p, rect, windowZoomed() ? kGlyphRestore : kGlyphMax, fg, 11);
        break;
    case HitKind::Close:
        drawGlyph(p, rect, kGlyphClose, fg, 11);
        break;
    case HitKind::Settings:
        if (m_isComic) {
            drawGlyph(p, rect, kGlyphSettings, fg, 15);
        } else {
            p.setFont(uiFont(13, true));
            p.setPen(fg);
            p.drawText(rect, Qt::AlignCenter, QStringLiteral("Aa"));
        }
        break;
    case HitKind::Toc:
        drawGlyph(p, rect, kGlyphList, fg, 15);
        break;
    default:
        break;
    }
    p.restore();
}

void ReadingWindow::drawSlider(QPainter &p, const QRectF &rect, double ratio, const Palette &pal) const
{
    p.save();
    const bool hovered = (m_hoverKind == HitKind::ProgressTrack);
    const bool active = hovered || m_draggingSlider;
    const qreal cy = rect.center().y();
    const qreal trackH = active ? 6.0 : 4.0;
    const QRectF track(rect.left(), cy - trackH / 2.0, rect.width(), trackH);
    QPainterPath tp;
    tp.addRoundedRect(track, trackH / 2.0, trackH / 2.0);
    p.fillPath(tp, pal.chromeTrack);

    // 细刻度：小说在章边界画细竖线（章太多就不画，避免糊成一片）；漫画每 10% 一个极淡的小点
    p.setPen(Qt::NoPen);
    if (!m_isComic) {
        const int cc = m_novel.chapterCount();
        if (cc > 1 && cc <= 80) {
            const QColor tick = pal.chromeMuted;
            for (int i = 1; i < cc; ++i) {
                const qreal tx = track.left() + track.width() * double(i) / double(cc);
                p.fillRect(QRectF(tx - 0.5, cy - 4.5, 1.0, 9.0), QColor(tick.red(), tick.green(), tick.blue(), 115));
            }
        }
    } else {
        for (int i = 1; i < 10; ++i) {
            const qreal tx = track.left() + track.width() * double(i) / 10.0;
            if (tx > track.left() + track.width() * ratio + 3.0)
                p.fillRect(QRectF(tx - 0.75, cy - 1.5, 1.5, 3.0), QColor(pal.chromeTrack.red(), pal.chromeTrack.green(), pal.chromeTrack.blue(), 90));
        }
    }

    const double fillW = qMax(0.0, track.width() * qBound(0.0, ratio, 1.0));
    if (fillW > 0.5) {
        QPainterPath fp;
        fp.addRoundedRect(QRectF(track.left(), track.top(), fillW, track.height()), trackH / 2.0, trackH / 2.0);
        p.fillPath(fp, pal.chromeFill);
    }

    // 圆点：悬停 / 拖动时放大，外面加一圈淡淡的光晕
    const QPointF knob(track.left() + fillW, cy);
    p.setPen(Qt::NoPen);
    if (active) {
        p.setBrush(QColor(pal.chromeFill.red(), pal.chromeFill.green(), pal.chromeFill.blue(), 46));
        p.drawEllipse(knob, 12.0, 12.0);
    }
    p.setBrush(pal.chromeFill);
    p.drawEllipse(knob, active ? 6.5 : 5.0, active ? 6.5 : 5.0);
    if (active) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(pal.chromeFill.red(), pal.chromeFill.green(), pal.chromeFill.blue(), 150), 1.0));
        p.drawEllipse(knob, 3.0, 3.0);
    }

    // 预览气泡（鼠标停在 / 拖动进度条时，显示目标页 / 章节 + 百分比）
    if (active && rect.width() > 1.0) {
        const double hoverRatio = m_draggingSlider
                ? qBound(0.0, ratio, 1.0)
                : qBound(0.0, (m_mousePos.x() - rect.left()) / rect.width(), 1.0);
        const QString tip = progressBubbleText(hoverRatio);
        if (!tip.isEmpty()) {
            QFont f = uiFont(11, true);
            const QFontMetricsF fm(f);
            const qreal bw = qMin<qreal>(220.0, fm.horizontalAdvance(tip) + 24.0);
            const qreal bh = 26.0;
            qreal bx = track.left() + track.width() * hoverRatio - bw / 2.0;
            bx = qBound(m_cardRect.left() + 8.0, bx, m_cardRect.right() - 8.0 - bw);
            const QRectF bubble(bx, cy - 18.0 - bh, bw, bh);
            QPainterPath bp;
            bp.addRoundedRect(bubble, 8.0, 8.0);
            p.fillPath(bp, QColor(0x24, 0x21, 0x1e, 245));
            p.setPen(QPen(QColor(255, 255, 255, 34), 1.0));
            p.drawPath(bp);
            // 小三角指向进度条
            const qreal tipX = qBound(bubble.left() + 12.0,
                                      track.left() + track.width() * hoverRatio,
                                      bubble.right() - 12.0);
            QPainterPath tri;
            tri.moveTo(tipX - 5.0, bubble.bottom() - 0.5);
            tri.lineTo(tipX + 5.0, bubble.bottom() - 0.5);
            tri.lineTo(tipX, bubble.bottom() + 5.0);
            tri.closeSubpath();
            p.fillPath(tri, QColor(0x24, 0x21, 0x1e, 245));
            p.setFont(f);
            p.setPen(QColor(0xf2, 0xee, 0xe5));
            p.drawText(bubble, Qt::AlignCenter, fm.elidedText(tip, Qt::ElideRight, bw - 12.0));
        }
    }
    p.restore();
}

QString ReadingWindow::progressBubbleText(double ratio) const
{
    ratio = qBound(0.0, ratio, 1.0);
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        if (pc <= 0)
            return QString();
        const int cur = qBound(0, m_pageIndex, pc - 1);
        const int ep = m_comic.episodeOfPage(cur);
        const int start = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
        const int cnt = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);
        const int local = qBound(0, int(std::floor(ratio * cnt)), cnt - 1);
        const QString prefix = m_comic.episodeCount() > 1 && ep >= 0
                ? QStringLiteral("第 %1 集 · ").arg(ep + 1) : QString();
        if (m_comicMode == ComicMode::Double) {
            const auto sp = ReaderMath::spreadForPage(local, cnt, true);
            if (sp.second >= 0)
                return prefix + QStringLiteral("第 %1–%2 页 · %3%").arg(sp.first + 1).arg(sp.second + 1)
                        .arg(qRound(double(sp.first) / cnt * 100.0));
        }
        return prefix + QStringLiteral("第 %1 页 · %2%").arg(local + 1).arg(qRound(double(local) / cnt * 100.0));
    }
    const int cc = m_novel.chapterCount();
    if (cc <= 0)
        return QString();
    const double pos = ratio * cc;
    const int ch = qBound(0, int(std::floor(pos)), cc - 1);
    const double frac = qBound(0.0, pos - ch, 1.0);
    QString title = m_novel.chapterTitle(ch);
    if (title.size() > 12)
        title = title.left(11) + QStringLiteral("…");
    return QStringLiteral("%1 · %2%").arg(title).arg(qRound((ch + frac) / cc * 100.0));
}

void ReadingWindow::paintChrome(QPainter &p, const Palette &pal)
{
    if (!m_ready || m_tocOpen || !m_chromeVisible)
        return;
    p.save();

    // ---- 顶 / 底条的背景 ----
    QRectF solidTop, solidBottom;
    if (pal.chromeSolid) {
        solidTop = QRectF(m_topBarRect.left(), m_topBarRect.top(), m_topBarRect.width(), 46.0);
        solidBottom = QRectF(m_bottomBarRect.left(), m_bottomBarRect.bottom() + 1.0 - 54.0,
                             m_bottomBarRect.width(), 54.0);
        p.fillRect(solidTop, pal.barBg);
        p.fillRect(QRectF(solidTop.left(), solidTop.bottom() - 1.0, solidTop.width(), 1.0), pal.barLine);
        p.fillRect(solidBottom, pal.barBg);
        p.fillRect(QRectF(solidBottom.left(), solidBottom.top(), solidBottom.width(), 1.0), pal.barLine);
    } else {
        QLinearGradient gt(m_topBarRect.topLeft(), m_topBarRect.bottomLeft());
        gt.setColorAt(0.0, QColor(14, 12, 10, 205));
        gt.setColorAt(0.55, QColor(14, 12, 10, 96));
        gt.setColorAt(1.0, QColor(14, 12, 10, 0));
        p.fillRect(m_topBarRect, gt);
        QLinearGradient gb(m_bottomBarRect.bottomLeft(), m_bottomBarRect.topLeft());
        gb.setColorAt(0.0, QColor(14, 12, 10, 215));
        gb.setColorAt(0.55, QColor(14, 12, 10, 100));
        gb.setColorAt(1.0, QColor(14, 12, 10, 0));
        p.fillRect(m_bottomBarRect, gb);
    }

    // ---- 顶条：书名 ----
    const QFont titleFont = uiFont(13, true);
    const QRectF titleRect(m_cardRect.left() + 22.0, m_topBarRect.top(),
                           qMax(40.0, m_cardRect.width() - 22.0 - 10.0 - 3 * 36.0 - 12.0), 46.0);
    p.setFont(titleFont);
    p.setPen(QColor(pal.chromeFg.red(), pal.chromeFg.green(), pal.chromeFg.blue(), 235));
    p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetricsF(titleFont).elidedText(m_book.title, Qt::ElideRight, titleRect.width()));

    // ---- 底条左侧：两行信息（漫画：当前页 + 模式；小说：章节序号 + 章节名）----
    const double barH = m_isComic ? 64.0 : 54.0;
    const double cy = m_cardRect.bottom() + 1.0 - barH / 2.0;
    const double infoLeft = m_cardRect.left() + 24.0;
    const double infoW = qMax(40.0, m_progressRect.left() - 14.0 - infoLeft);
    const QRectF line1(infoLeft, cy - 20.0, infoW, 20.0);
    const QRectF line2(infoLeft, cy + 1.0, infoW, 18.0);
    p.setFont(uiFont(11));
    p.setPen(pal.chromeMuted);
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        const int cur = qBound(0, m_pageIndex, qMax(0, pc - 1));
        const int ep = m_comic.episodeOfPage(cur);
        const int epStart = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
        const int epCount = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);
        const int local = qBound(0, cur - epStart, epCount - 1);
        QString curNum, totalStr, sub;
        if (m_comicMode == ComicMode::Double) {
            const auto sp = ReaderMath::spreadForPage(local, epCount, true);
            curNum = sp.second >= 0 ? QStringLiteral("%1–%2").arg(sp.first + 1).arg(sp.second + 1)
                                    : QStringLiteral("%1").arg(sp.first + 1);
            totalStr = QStringLiteral(" / %1").arg(epCount);
            sub = QStringLiteral("双页");
        } else if (m_comicMode == ComicMode::Scroll) {
            curNum = QStringLiteral("%1").arg(local + 1);
            totalStr = QStringLiteral(" / %1").arg(epCount);
            sub = QStringLiteral("卷轴");
        } else {
            curNum = QStringLiteral("%1").arg(local + 1);
            totalStr = QStringLiteral(" / %1").arg(epCount);
            sub = QStringLiteral("单页");
        }
        if (m_comic.episodeCount() > 1 && ep >= 0)
            sub += QStringLiteral(" · 第 %1 集 %2").arg(ep + 1).arg(m_comic.episodeTitle(ep));
        if (qAbs(m_zoom - 1.0) > 0.001)
            sub += QStringLiteral(" · %1%").arg(qRound(m_zoom * 100.0));
        const QFont f1 = uiFont(15, true);
        const QFont f2 = uiFont(12);
        p.setFont(f1);
        p.setPen(pal.chromeFg);
        p.drawText(line1, Qt::AlignVCenter | Qt::AlignLeft, curNum);
        const qreal w1 = QFontMetricsF(f1).horizontalAdvance(curNum);
        p.setFont(f2);
        p.setPen(pal.chromeMuted);
        p.drawText(QRectF(line1.left() + w1, line1.top(), qMax(0.0, line1.width() - w1), line1.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, totalStr);
        p.setFont(uiFont(11));
        p.setPen(pal.chromeMuted);
        p.drawText(line2, Qt::AlignVCenter | Qt::AlignLeft, QFontMetricsF(uiFont(11)).elidedText(sub, Qt::ElideRight, infoW));
    } else {
        p.setFont(uiFont(13, true));
        p.setPen(pal.chromeFg);
        p.drawText(line1, Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("第 %1 / %2 章").arg(m_chapter + 1).arg(m_novel.chapterCount()));
        const QString title = m_novel.chapterTitle(m_chapter);
        p.setFont(uiFont(11));
        p.setPen(pal.chromeMuted);
        p.drawText(line2, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(uiFont(11)).elidedText(title, Qt::ElideRight, infoW));
    }

    // ---- 进度条 ----
    drawSlider(p, m_progressRect, progressRatio(), pal);

    // ---- 按钮 ----
    for (const Hit &h : m_hits) {
        const bool hover = (m_hoverKind == h.kind && m_hoverArg == h.arg);
        const bool pressed = (m_pressedKind == h.kind && m_pressedArg == h.arg);
        switch (h.kind) {
        case HitKind::Minimize:
        case HitKind::Maximize:
        case HitKind::Close:
        case HitKind::Settings:
        case HitKind::Toc:
            drawIconButton(p, h.rect, h.kind, hover, pressed, pal);
            break;
        default:
            break;
        }
    }

    // ---- 设置面板 ----
    if (m_settingsOpen)
        paintPanel(p, pal);
    p.restore();
}

void ReadingWindow::paintPanel(QPainter &p, const Palette &pal)
{
    if (!m_settingsOpen || m_panelRect.isEmpty())
        return;
    p.save();
    QPainterPath path;
    path.addRoundedRect(m_panelRect.adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    p.fillPath(path, pal.panelBg);
    p.setPen(QPen(pal.panelBorder, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);

    // 行标签
    const QStringList labels = m_isComic
            ? QStringList{QStringLiteral("阅读模式"), QStringLiteral("缩放"), QStringLiteral("页间距")}
            : QStringList{QStringLiteral("字号"), QStringLiteral("行距"), QStringLiteral("主题")};
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    for (int i = 0; i < labels.size(); ++i) {
        const QRectF lr(m_panelRect.left() + 16.0, m_panelRect.top() + 16.0 + i * 42.0, 52.0, 30.0);
        p.drawText(lr, Qt::AlignVCenter | Qt::AlignLeft, labels.at(i));
    }

    // 控件（矩形已经在 rebuildHits 里算好，这里只画）
    const double presets[3] = {1.4, 1.8, 2.2};
    QRectF fontDownRect, fontUpRect;
    for (const Hit &h : m_hits) {
        const bool hover = (m_hoverKind == h.kind && m_hoverArg == h.arg);
        const bool pressed = (m_pressedKind == h.kind && m_pressedArg == h.arg);
        switch (h.kind) {
        case HitKind::ModeSingle:
            drawSegChip(p, h.rect, QStringLiteral("单页"), m_comicMode == ComicMode::Single, hover, pressed, true, pal);
            break;
        case HitKind::ModeDouble:
            drawSegChip(p, h.rect, QStringLiteral("双页"), m_comicMode == ComicMode::Double, hover, pressed, true, pal);
            break;
        case HitKind::ModeScroll:
            drawSegChip(p, h.rect, QStringLiteral("卷轴"), m_comicMode == ComicMode::Scroll, hover, pressed, true, pal);
            break;
        case HitKind::ZoomOut:
            drawSegChip(p, h.rect, QStringLiteral("−"), false, hover, pressed, m_zoom > kMinZoom + 0.001, pal);
            break;
        case HitKind::ZoomReset:
            drawSegChip(p, h.rect, QStringLiteral("%1%").arg(qRound(m_zoom * 100.0)), false, hover, pressed, true, pal);
            break;
        case HitKind::ZoomIn:
            drawSegChip(p, h.rect, QStringLiteral("+"), false, hover, pressed, m_zoom < kMaxZoom - 0.001, pal);
            break;
        case HitKind::PageGap: {
            const int idx = qBound(0, h.arg, 3);
            const int val = kGapPresets[idx];
            const bool active = (m_pageGap == val);
            drawSegChip(p, h.rect, val == 0 ? QStringLiteral("无") : QString::number(val), active, hover, pressed,
                        true, pal);
            break;
        }
        case HitKind::FontDown:
            drawSegChip(p, h.rect, QStringLiteral("A−"), false, hover, pressed,
                        m_novelFontPx > AppSettings::kMinNovelFontSize, pal);
            fontDownRect = h.rect;
            break;
        case HitKind::FontUp:
            drawSegChip(p, h.rect, QStringLiteral("A+"), false, hover, pressed,
                        m_novelFontPx < AppSettings::kMaxNovelFontSize, pal);
            fontUpRect = h.rect;
            break;
        case HitKind::LineHeight: {
            const int idx = qBound(0, h.arg, 2);
            const bool active = qAbs(m_novelLineHeight - presets[idx]) < 0.05;
            drawSegChip(p, h.rect, QStringLiteral("%1").arg(presets[idx], 0, 'f', 1), active, hover, pressed, true, pal);
            break;
        }
        case HitKind::ThemePaper:
            drawThemeChip(p, h.rect, QStringLiteral("纸白"), QColor(0xf4, 0xf0, 0xe6),
                          m_novelTheme == NovelTheme::Paper, hover, pressed, pal);
            break;
        case HitKind::ThemeSepia:
            drawThemeChip(p, h.rect, QStringLiteral("暖黄"), QColor(0xf0, 0xe2, 0xc4),
                          m_novelTheme == NovelTheme::Sepia, hover, pressed, pal);
            break;
        case HitKind::ThemeNight:
            drawThemeChip(p, h.rect, QStringLiteral("墨黑"), QColor(0x1e, 0x1c, 0x19),
                          m_novelTheme == NovelTheme::Night, hover, pressed, pal);
            break;
        default:
            break;
        }
    }
    // 字号数值（A− 与 A+ 之间）
    if (!m_isComic && !fontDownRect.isEmpty() && !fontUpRect.isEmpty()) {
        p.setFont(uiFont(13, true));
        p.setPen(pal.barText);
        p.drawText(QRectF(fontDownRect.right(), fontDownRect.top(),
                          qMax(0.0, fontUpRect.left() - fontDownRect.right()), fontDownRect.height()),
                   Qt::AlignCenter, QString::number(m_novelFontPx));
    }
    p.restore();
}

// =====================================================================
// 绘制：漫画舞台
// =====================================================================

void ReadingWindow::paintComic(QPainter &p, const Palette &pal)
{
    const int pc = m_comic.pageCount();
    if (pc <= 0 || m_stageRect.isEmpty())
        return;

    const QRectF stage = m_stageRect;
    p.save();
    p.setClipRect(stage);

    if (m_comicMode == ComicMode::Scroll) {
        ensureScrollMetrics();
        const double stageH = stage.height();
        const double x0 = stage.left() + (stage.width() - m_scrollDisplayW) / 2.0 - m_scrollPanX;
        const int wpx = qMax(1, qRound(m_scrollDisplayW));
        for (int i = 0; i < pc; ++i) {
            const double top = m_scrollTops.value(i, 0.0);
            const double h = m_scrollHeights.value(i, 0.0);
            if (top + h < m_scrollY - 2.0 || top > m_scrollY + stageH + 2.0)
                continue;
            const QPixmap pm = scaledPage(i, QSize(wpx, qMax(1, qRound(h))));
            const QRectF target(x0, stage.top() + top - m_scrollY, m_scrollDisplayW, h);
            if (pm.isNull())
                drawBrokenPage(p, target, i, pal.stageText, pal.stageMuted);
            else
                p.drawPixmap(QPointF(qRound(x0), qRound(target.top())), pm);
        }
        p.restore();
        return;
    }

    // ---- 单页 / 双页：画面贴满舞台，上下 / 左右都不留白边 ----
    QVector<int> pages;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        pages.append(sp.first);
        if (sp.second >= 0)
            pages.append(sp.second);
    } else {
        pages.append(qBound(0, m_pageIndex, pc - 1));
    }

    // 单页：整页贴满舞台短边；双页：两页作为整体一起缩放（总宽 + 页间距、取最高页），
    // 两页等高并尽量撑满舞台，而不是各自在半宽盒子里缩得不一样大
    const double gap = double(m_pageGap);
    double nativeW = 0.0;
    double nativeH = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        nativeW += qMax(1, sz.width());
        nativeH = qMax(nativeH, double(qMax(1, sz.height())));
    }
    if (pages.size() == 2)
        nativeW += gap;
    const double availW = qMax(1.0, stage.width());
    const double availH = qMax(1.0, stage.height());
    const double fit = qMin(availW / qMax(1.0, nativeW), availH / qMax(1.0, nativeH));

    QVector<QSize> targets;
    double totalW = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        const QSize t(qMax(1, qRound(sz.width() * fit * m_zoom)), qMax(1, qRound(sz.height() * fit * m_zoom)));
        targets.append(t);
        totalW += t.width();
    }
    if (pages.size() == 2)
        totalW += gap;

    double x = stage.left() + (stage.width() - totalW) / 2.0 + m_pan.x();
    for (int i = 0; i < pages.size(); ++i) {
        const int pg = pages.at(i);
        const QSize t = targets.at(i);
        const double y = stage.top() + (stage.height() - t.height()) / 2.0 + m_pan.y();
        const QPixmap pm = scaledPage(pg, t);
        const QRectF target(x, y, t.width(), t.height());
        if (pm.isNull())
            drawBrokenPage(p, target, pg, pal.stageText, pal.stageMuted);
        else
            p.drawPixmap(QPointF(qRound(x), qRound(y)), pm);
        x += t.width() + gap;
    }
    p.restore();
}

QSize ReadingWindow::pageSize(int page)
{
    const auto it = m_pageSizes.constFind(page);
    if (it != m_pageSizes.constEnd())
        return it.value();
    QSize sz = m_comic.imageSize(page);
    if (!sz.isValid() || sz.isEmpty())
        sz = QSize(3, 4);
    m_pageSizes.insert(page, sz);
    return sz;
}

QSizeF ReadingWindow::comicContentSize()
{
    if (!m_isComic || m_comic.pageCount() <= 0 || m_stageRect.isEmpty())
        return QSizeF();
    QVector<int> pages;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        pages.append(sp.first);
        if (sp.second >= 0)
            pages.append(sp.second);
    } else {
        pages.append(qBound(0, m_pageIndex, m_comic.pageCount() - 1));
    }
    const double gap = double(m_pageGap);
    double nativeW = 0.0;
    double nativeH = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        nativeW += qMax(1, sz.width());
        nativeH = qMax(nativeH, double(qMax(1, sz.height())));
    }
    if (pages.size() == 2)
        nativeW += gap;
    const double fit = qMin(m_stageRect.width() / qMax(1.0, nativeW),
                            m_stageRect.height() / qMax(1.0, nativeH)) * m_zoom;
    double totalW = pages.size() == 2 ? gap : 0.0;
    double maxH = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        totalW += qMax(1, qRound(sz.width() * fit));
        maxH = qMax(maxH, double(qMax(1, qRound(sz.height() * fit))));
    }
    return QSizeF(totalW, maxH);
}

void ReadingWindow::clampPan()
{
    if (!m_isComic || !m_ready || m_comicMode == ComicMode::Scroll) {
        m_pan = QPointF();
        return;
    }
    const QSizeF cs = comicContentSize();
    const double maxX = qMax(0.0, (cs.width() - m_stageRect.width()) / 2.0);
    const double maxY = qMax(0.0, (cs.height() - m_stageRect.height()) / 2.0);
    m_pan.setX(qBound(-maxX, m_pan.x(), maxX));
    m_pan.setY(qBound(-maxY, m_pan.y(), maxY));
}

// =====================================================================
// 漫画：缓存 / 预加载
// =====================================================================

QSet<int> ReadingWindow::comicVisiblePages()
{
    QSet<int> s;
    if (!m_isComic)
        return s;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return s;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        s.insert(sp.first);
        if (sp.second >= 0)
            s.insert(sp.second);
    } else if (m_comicMode == ComicMode::Scroll) {
        const int cur = currentScrollPage();
        s.insert(cur);
        if (cur + 1 < pc)
            s.insert(cur + 1);
    } else {
        s.insert(qBound(0, m_pageIndex, pc - 1));
    }
    return s;
}

QImage ReadingWindow::imageFor(int page)
{
    const auto it = m_images.constFind(page);
    if (it != m_images.constEnd())
        return it.value();

    QImage img;
    if (!m_failedPages.contains(page)) {
        QString err;
        img = m_comic.image(page, &err);
        if (img.isNull()) {
            m_failedPages.insert(page);
            qWarning().noquote() << QStringLiteral("阅读窗口：第 %1 页解码失败：%2").arg(page + 1).arg(err);
        }
    }
    m_images.insert(page, img);
    m_imageOrder.append(page);
    trimImageCache();
    return img;
}

void ReadingWindow::trimImageCache()
{
    const int limit = m_settings ? qMax(4, m_settings->preloadPages() + 2) : 6;
    if (m_images.size() <= limit)
        return;
    const QSet<int> keep = comicVisiblePages();
    for (int i = 0; i < m_imageOrder.size() && m_images.size() > limit; ) {
        const int pg = m_imageOrder.at(i);
        if (keep.contains(pg)) {
            ++i;
            continue;
        }
        m_images.remove(pg);
        m_imageOrder.removeAt(i);
    }
}

void ReadingWindow::invalidateScaledCache()
{
    m_scaledCache.clear();
}

QPixmap ReadingWindow::scaledPage(int page, const QSize &target)
{
    const qreal dpr = devicePixelRatioF();
    for (const ScaledEntry &e : m_scaledCache) {
        if (e.page == page && e.target == target && qFuzzyCompare(e.dpr, dpr))
            return e.pix;
    }
    QPixmap pm;
    const QImage img = imageFor(page);
    if (!img.isNull()) {
        const QSize px(qMax(1, qRound(target.width() * dpr)), qMax(1, qRound(target.height() * dpr)));
        pm = QPixmap::fromImage(img.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(dpr);
    }
    if (m_scaledCache.size() >= 4)
        m_scaledCache.removeFirst();
    m_scaledCache.append({page, target, dpr, pm});
    return pm;
}

void ReadingWindow::schedulePreload()
{
    if (!m_ready || !m_isComic || m_preloadPending)
        return;
    m_preloadPending = true;
    QTimer::singleShot(0, this, [this] {
        m_preloadPending = false;
        preloadAround();
    });
}

void ReadingWindow::preloadAround()
{
    if (!m_ready || !m_isComic)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    const int n = m_settings ? qBound(1, m_settings->preloadPages(), 8) : 4;
    QVector<int> wanted;
    if (m_comicMode == ComicMode::Scroll) {
        ensureScrollMetrics();
        const int cur = currentScrollPage();
        for (int i = cur + 1; i < qMin(pc, cur + 1 + n); ++i)
            wanted.append(i);
    } else if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        const int start = (sp.second >= 0 ? sp.second : sp.first) + 1;
        for (int i = start; i < qMin(pc, start + n); ++i)
            wanted.append(i);
    } else {
        for (int i = m_pageIndex + 1; i < qMin(pc, m_pageIndex + 1 + n); ++i)
            wanted.append(i);
    }
    for (int i : wanted) {
        if (!m_images.contains(i) && !m_failedPages.contains(i))
            imageFor(i);
    }
}

// =====================================================================
// 漫画：翻页 / 模式 / 缩放 / 卷轴
// =====================================================================

int ReadingWindow::comicVisibleLastPage()
{
    if (!m_isComic)
        return 0;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return 0;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        return sp.second >= 0 ? sp.second : sp.first;
    }
    if (m_comicMode == ComicMode::Scroll)
        return currentScrollPage();
    return qBound(0, m_pageIndex, pc - 1);
}

void ReadingWindow::setComicMode(ComicMode mode, bool persist)
{
    if (!m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    if (m_comicMode == mode) {
        update();
        return;
    }
    if (m_comicMode == ComicMode::Scroll)
        m_pageIndex = currentScrollPage();

    m_comicMode = mode;
    m_zoom = 1.0;
    m_pan = QPointF();
    m_scrollPanX = 0.0;
    m_scrollY = 0.0;
    m_wheelAccum = 0;
    m_scrollMetricsDirty = true;
    invalidateScaledCache();

    if (mode == ComicMode::Double)
        m_pageIndex = comicSpread(m_pageIndex).first;
    m_pageIndex = qBound(0, m_pageIndex, pc - 1);
    if (mode == ComicMode::Scroll) {
        ensureScrollMetrics();
        centerScrollOnPage(m_pageIndex);
    }
    if (persist) {
        const QString modeKey = mode == ComicMode::Double ? QStringLiteral("double")
                : mode == ComicMode::Scroll ? QStringLiteral("scroll")
                : QStringLiteral("single");
        // 每本漫画单独记忆（book_comic_modes）；全局 reading/mode 同步更新，作为没记录过的书的默认值
        if (m_settings)
            m_settings->setReadingMode(modeKey);
        if (m_database && m_database->isOpen()) {
            QString err;
            ReadingDao(*m_database).saveComicMode(m_bookId, modeKey, &err);
            if (!err.isEmpty())
                qWarning().noquote() << QStringLiteral("阅读窗口：保存每本漫画的阅读模式失败：%1").arg(err);
        }
    }
    clampPan();
    rebuildHits();
    markProgressDirty();
    update();
    schedulePreload();
}

void ReadingWindow::setComicPageGap(int gap)
{
    if (!m_isComic || !m_ready)
        return;
    gap = qBound(AppSettings::kMinComicPageGap, gap, AppSettings::kMaxComicPageGap);
    if (gap == m_pageGap)
        return;
    const int curPage = (m_comicMode == ComicMode::Scroll) ? currentScrollPage() : m_pageIndex;
    m_pageGap = gap;
    if (m_settings)
        m_settings->setComicPageGap(gap);
    m_pan = QPointF();
    m_scrollMetricsDirty = true;
    invalidateScaledCache();
    if (m_comicMode == ComicMode::Scroll) {
        ensureScrollMetrics();
        centerScrollOnPage(curPage);
    } else {
        clampPan();
    }
    rebuildHits();
    update();
    schedulePreload();
}

void ReadingWindow::setComicPage(int pageIndex, bool resetPan)
{
    if (!m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    pageIndex = qBound(0, pageIndex, pc - 1);
    if (resetPan) {
        m_pan = QPointF();
        m_scrollPanX = 0.0;
    }
    if (m_comicMode == ComicMode::Double)
        m_pageIndex = comicSpread(pageIndex).first;
    else
        m_pageIndex = pageIndex;
    if (m_comicMode == ComicMode::Scroll)
        centerScrollOnPage(pageIndex);
    markProgressDirty();
    update();
    schedulePreload();
}

void ReadingWindow::nextComicStep()
{
    if (!m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    if (m_comicMode == ComicMode::Scroll) {
        scrollComicBy(m_stageRect.height() * 0.86);
        return;
    }
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        const int ep = m_comic.episodeOfPage(sp.first);
        if (ep < 0)
            return;
        const int start = m_comic.firstPageOfEpisode(ep);
        const int count = qMax(1, m_comic.episodePageCount(ep));
        const int local = sp.first - start;
        const int nextLocal = ReaderMath::nextSpreadStart(local, count, true);
        if (nextLocal != local)
            setComicPage(start + nextLocal, true);
        else if (ep + 1 < m_comic.episodeCount())
            setComicPage(m_comic.firstPageOfEpisode(ep + 1), true);   // 这一集读完，进入下一集第一页
        return;
    }
    if (m_pageIndex < pc - 1)
        setComicPage(m_pageIndex + 1, true);
}

void ReadingWindow::prevComicStep()
{
    if (!m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    if (m_comicMode == ComicMode::Scroll) {
        scrollComicBy(-m_stageRect.height() * 0.86);
        return;
    }
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(m_pageIndex);
        const int ep = m_comic.episodeOfPage(sp.first);
        if (ep < 0)
            return;
        const int start = m_comic.firstPageOfEpisode(ep);
        const int count = qMax(1, m_comic.episodePageCount(ep));
        const int local = sp.first - start;
        const int prevLocal = ReaderMath::prevSpreadStart(local, count, true);
        if (prevLocal != local) {
            setComicPage(start + prevLocal, true);
        } else if (ep > 0) {
            // 回到上一集的最后一屏
            const int prevEp = ep - 1;
            const int pStart = m_comic.firstPageOfEpisode(prevEp);
            const int pCount = qMax(1, m_comic.episodePageCount(prevEp));
            const auto psp = ReaderMath::spreadForPage(pCount - 1, pCount, true);
            setComicPage(pStart + psp.first, true);
        }
        return;
    }
    if (m_pageIndex > 0)
        setComicPage(m_pageIndex - 1, true);
}

void ReadingWindow::scrollComicBy(double delta)
{
    if (!m_isComic || m_comicMode != ComicMode::Scroll)
        return;
    ensureScrollMetrics();
    const double maxY = qMax(0.0, m_scrollTotalH - m_stageRect.height());
    m_scrollY = qBound(0.0, m_scrollY + delta, maxY);
    m_pageIndex = currentScrollPage();
    markProgressDirty();
    update();
    schedulePreload();
}

void ReadingWindow::setComicZoom(double zoom)
{
    if (!m_isComic || !m_ready)
        return;
    const double z = qBound(kMinZoom, zoom, kMaxZoom);
    if (qFuzzyCompare(z, m_zoom))
        return;
    if (m_comicMode == ComicMode::Scroll) {
        ensureScrollMetrics();
        const double oldMax = qMax(1.0, m_scrollTotalH - m_stageRect.height());
        const double frac = m_scrollY / oldMax;
        m_zoom = z;
        m_scrollMetricsDirty = true;
        ensureScrollMetrics();
        const double newMax = qMax(0.0, m_scrollTotalH - m_stageRect.height());
        m_scrollY = qBound(0.0, frac * newMax, newMax);
        m_pageIndex = currentScrollPage();
    } else {
        m_zoom = z;
        clampPan();
    }
    invalidateScaledCache();
    update();
    schedulePreload();
}

void ReadingWindow::ensureScrollMetrics()
{
    if (!m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0 || m_stageRect.isEmpty())
        return;
    if (!m_scrollMetricsDirty && m_scrollTops.size() == pc)
        return;

    const double stageW = m_stageRect.width();
    const double gap = double(m_pageGap);
    m_scrollDisplayW = qMax(80.0, stageW * m_zoom);
    m_scrollTops.resize(pc);
    m_scrollHeights.resize(pc);
    double y = 0.0;
    for (int i = 0; i < pc; ++i) {
        const QSize sz = pageSize(i);
        const double h = qMax(1.0, std::floor(m_scrollDisplayW * double(sz.height()) / double(qMax(1, sz.width())) + 0.5));
        m_scrollTops[i] = y;
        m_scrollHeights[i] = h;
        y += h + gap;
    }
    m_scrollTotalH = qMax(0.0, y - gap);     // 末页最后一行贴底，不留尾部空白
    m_scrollMetricsDirty = false;

    const double maxY = qMax(0.0, m_scrollTotalH - m_stageRect.height());
    m_scrollY = qBound(0.0, m_scrollY, maxY);
    m_scrollPanX = qBound(0.0, m_scrollPanX, qMax(0.0, m_scrollDisplayW - stageW));
}

int ReadingWindow::currentScrollPage()
{
    if (!m_isComic)
        return 0;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return 0;
    ensureScrollMetrics();
    const double probe = m_scrollY + m_stageRect.height() * 0.35;
    for (int i = 0; i < pc; ++i) {
        if (m_scrollTops.value(i) + m_scrollHeights.value(i) > probe)
            return i;
    }
    return pc - 1;
}

void ReadingWindow::clampScroll()
{
    const double maxY = qMax(0.0, m_scrollTotalH - m_stageRect.height());
    m_scrollY = qBound(0.0, m_scrollY, maxY);
}

void ReadingWindow::centerScrollOnPage(int page)
{
    if (!m_isComic || !m_ready)
        return;
    ensureScrollMetrics();
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    page = qBound(0, page, pc - 1);
    m_scrollY = m_scrollTops.value(page, 0.0);
    clampScroll();
    m_pageIndex = currentScrollPage();
}

// =====================================================================
// 小说：文档 / 滚动 / 目录
// =====================================================================

double ReadingWindow::currentNovelTextWidth() const
{
    const double pad = m_stageRect.width() > 700.0 ? 80.0 : 40.0;
    return qMax(220.0, qMin(700.0, m_stageRect.width() - 2.0 * pad));
}

double ReadingWindow::novelFraction() const
{
    if (m_docMaxScroll <= 1.0)
        return 0.0;
    return qBound(0.0, m_scrollY / m_docMaxScroll, 1.0);
}

void ReadingWindow::ensureNovelDoc()
{
    if (!m_novel.isOpen() || m_stageRect.isEmpty())
        return;
    const double w = currentNovelTextWidth();
    if (!m_doc || m_docDirty || qAbs(w - m_docTextW) > 0.5)
        rebuildNovelDoc(true);
}

void ReadingWindow::rebuildNovelDoc(bool keepFraction)
{
    if (!m_novel.isOpen())
        return;
    const double oldFrac = novelFraction();
    const double textW = currentNovelTextWidth();
    const int chapterCount = m_novel.chapterCount();
    m_chapter = qBound(0, m_chapter, qMax(0, chapterCount - 1));
    if (m_stageRect.isEmpty())
        return;

    const Palette pal = palette();
    auto doc = std::make_unique<QTextDocument>();
    doc->setDocumentMargin(0.0);
    doc->setTextWidth(textW);

    QTextCursor cur(doc.get());
    bool firstBlock = true;
    auto addBlock = [&cur, &firstBlock](const QTextBlockFormat &bf, const QTextCharFormat &cf, const QString &text) {
        if (firstBlock) {
            cur.setBlockFormat(bf);
            cur.setBlockCharFormat(cf);
            firstBlock = false;
        } else {
            cur.insertBlock(bf, cf);
        }
        if (!text.isEmpty())
            cur.insertText(text, cf);
    };

    // ---- 章标题 ----
    {
        QTextBlockFormat bf;
        bf.setTopMargin(0);
        bf.setBottomMargin(22);
        bf.setLineHeight(130, QTextBlockFormat::ProportionalHeight);
        QFont tf(QStringLiteral("Microsoft YaHei UI"));
        tf.setPixelSize(qBound(22, m_novelFontPx + 10, 34));
        tf.setWeight(QFont::DemiBold);
        QTextCharFormat cf;
        cf.setFont(tf);
        cf.setForeground(pal.stageText);
        addBlock(bf, cf, m_novel.chapterTitle(m_chapter));
    }

    // ---- 正文 ----
    {
        QFont body;
        body.setFamilies({QStringLiteral("Source Han Serif SC"), QStringLiteral("Noto Serif SC"),
                          QStringLiteral("SimSun"), QStringLiteral("Microsoft YaHei UI")});
        body.setPixelSize(m_novelFontPx);
        QTextCharFormat cf;
        cf.setFont(body);
        cf.setForeground(pal.stageText);

        const QStringList lines = m_novel.chapterText(m_chapter).split(QLatin1Char('\n'));
        const int lineHeightPct = qRound(m_novelLineHeight * 100.0);
        for (const QString &rawLine : lines) {
            const QString line = rawLine.trimmed();
            QTextBlockFormat bf;
            bf.setTopMargin(0);
            bf.setBottomMargin(line.isEmpty() ? qRound(m_novelFontPx * 0.6) : 0);
            bf.setLineHeight(lineHeightPct, QTextBlockFormat::ProportionalHeight);
            bf.setTextIndent(line.isEmpty() ? 0.0 : double(m_novelFontPx) * 2.0);   // 首行缩进两字
            addBlock(bf, cf, line);
        }
    }

    // ---- 全书完（最后一章末尾） ----
    if (m_chapter == chapterCount - 1) {
        QTextBlockFormat bf;
        bf.setAlignment(Qt::AlignHCenter);
        bf.setTopMargin(qRound(m_novelFontPx * 2.2));
        bf.setBottomMargin(qRound(m_novelFontPx * 0.8));
        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(qMax(12, m_novelFontPx - 4));
        QTextCharFormat cf;
        cf.setFont(f);
        cf.setForeground(pal.stageMuted);
        addBlock(bf, cf, QStringLiteral("· 全 书 完 ·"));
    }

    m_doc = std::move(doc);
    m_docTextW = textW;
    m_docDirty = false;
    const double docH = m_doc->size().height();
    m_docMaxScroll = qMax(0.0, docH + kNovelTopPad + kNovelBottomPad - m_stageRect.height());
    if (keepFraction)
        m_scrollY = qBound(0.0, oldFrac * m_docMaxScroll, m_docMaxScroll);
    else
        m_scrollY = qBound(0.0, m_scrollY, m_docMaxScroll);
}

void ReadingWindow::paintNovel(QPainter &p, const Palette &pal)
{
    if (!m_novel.isOpen() || m_stageRect.isEmpty())
        return;
    p.save();
    p.setClipRect(m_stageRect);
    ensureNovelDoc();

    if (m_doc) {
        QAbstractTextDocumentLayout::PaintContext ctx;
        ctx.palette.setColor(QPalette::Text, pal.stageText);
        ctx.clip = QRectF(0.0, m_scrollY - kNovelTopPad, m_docTextW, m_stageRect.height());
        p.save();
        p.translate(m_stageRect.left() + (m_stageRect.width() - m_docTextW) / 2.0,
                    m_stageRect.top() + kNovelTopPad - m_scrollY);
        m_doc->documentLayout()->draw(&p, ctx);
        p.restore();
    }

    if (m_tocOpen)
        paintToc(p, pal);
    p.restore();
}

QRectF ReadingWindow::tocListRect() const
{
    return QRectF(m_tocRect.left(), m_tocRect.top() + kTocHeaderH, m_tocRect.width(),
                  qMax(0.0, m_tocRect.height() - kTocHeaderH));
}

int ReadingWindow::tocMaxScroll() const
{
    const QRectF list = tocListRect();
    if (list.height() <= 0.0)
        return 0;
    const double content = 6.0 + m_novel.chapterCount() * kTocRowH + 10.0;
    return qMax(0, int(std::ceil(content - list.height())));
}

void ReadingWindow::scrollTocToChapter()
{
    const QRectF list = tocListRect();
    if (list.height() <= 0.0)
        return;
    const double rowTop = 6.0 + m_chapter * kTocRowH;
    int target = m_tocScroll;
    if (rowTop < target + 8.0)
        target = int(rowTop - 8.0);
    else if (rowTop + kTocRowH > target + list.height() - 8.0)
        target = int(rowTop + kTocRowH - list.height() + 8.0);
    m_tocScroll = qBound(0, target, tocMaxScroll());
}

void ReadingWindow::scrollTocBy(double delta)
{
    m_tocScroll = qBound(0, qRound(m_tocScroll + delta), tocMaxScroll());
    rebuildHits();
    update();
}

void ReadingWindow::paintToc(QPainter &p, const Palette &pal)
{
    const QRectF dr = m_tocRect;
    if (dr.isEmpty())
        return;

    p.save();
    p.setClipRect(m_stageRect);

    // 抽屉右边压一层很淡的遮罩，让目录浮在正文上面（点外面就收起）
    const QRectF outside(dr.right(), m_stageRect.top(),
                         qMax(0.0, m_stageRect.right() - dr.right()), m_stageRect.height());
    if (!outside.isEmpty()) {
        p.fillRect(outside, QColor(20, 17, 13, 64));
    }
    p.fillRect(dr, pal.barBg);
    p.fillRect(QRectF(dr.right() - 1.0, dr.top(), 1.0, dr.height()), pal.barLine);

    // 标题：目录 + 共 N 章
    p.setFont(uiFont(16, true));
    p.setPen(pal.barText);
    p.drawText(QRectF(dr.left() + 22.0, dr.top(), dr.width() - 44.0, kTocHeaderH),
               Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("目录"));
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    p.drawText(QRectF(dr.left() + 22.0, dr.top(), dr.width() - 44.0, kTocHeaderH),
               Qt::AlignVCenter | Qt::AlignRight,
               QStringLiteral("共 %1 章").arg(m_novel.chapterCount()));
    p.fillRect(QRectF(dr.left(), dr.top() + kTocHeaderH - 1.0, dr.width() - 1.0, 1.0), pal.barLine);

    // 列表
    const QRectF list = tocListRect();
    p.save();
    p.setClipRect(list);
    const QFont listFont = uiFont(13);
    const QFont curFont = uiFont(13, true);
    const QFont numFont = uiFont(11);
    const QFontMetricsF listFm(listFont);
    const QFontMetricsF curFm(curFont);
    const int n = m_novel.chapterCount();
    const int firstRow = qMax(0, int((m_tocScroll - 6) / kTocRowH));
    for (int i = firstRow; i < n; ++i) {
        const double y = list.top() + 6.0 + i * kTocRowH - m_tocScroll;
        if (y > list.bottom())
            break;
        const QRectF row(dr.left() + 12.0, y, dr.width() - 30.0, kTocRowH - 6.0);
        const bool cur = (i == m_chapter);
        const bool hov = (m_hoverKind == HitKind::TocRow && m_hoverArg == i);
        if (cur) {
            QPainterPath rp;
            rp.addRoundedRect(row, 8, 8);
            p.fillPath(rp, pal.accentSoft);
        } else if (hov) {
            QPainterPath rp;
            rp.addRoundedRect(row, 8, 8);
            p.fillPath(rp, pal.barHover);
        }
        // 左侧细竖条标当前章
        if (cur) {
            QPainterPath bar;
            bar.addRoundedRect(QRectF(row.left(), row.top() + 8.0, 2.5, row.height() - 16.0), 1.25, 1.25);
            p.fillPath(bar, pal.accent);
        }
        // 序号
        p.setFont(numFont);
        p.setPen(cur ? pal.accentText : pal.barMuted);
        p.drawText(QRectF(row.left() + 14.0, row.top(), 26.0, row.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, QString::number(i + 1));
        // 标题
        p.setFont(cur ? curFont : listFont);
        p.setPen(cur ? pal.accentText : (hov ? pal.barText : pal.barText));
        const QRectF tr(row.left() + 42.0, row.top(), row.width() - 52.0, row.height());
        const QString shown = (cur ? curFm : listFm).elidedText(m_novel.chapterTitle(i), Qt::ElideRight, tr.width());
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, shown);
    }
    p.restore();

    // 滚动条
    const int maxS = tocMaxScroll();
    if (maxS > 0) {
        const double listH = list.height();
        const double total = listH + maxS;
        const double thumbH = qMax(28.0, listH * listH / total);
        const double thumbY = list.top() + (listH - thumbH) * (double(m_tocScroll) / double(maxS));
        QPainterPath sp;
        sp.addRoundedRect(QRectF(dr.right() - 10.0, thumbY, 3.5, thumbH), 1.75, 1.75);
        p.fillPath(sp, QColor(pal.barMuted.red(), pal.barMuted.green(), pal.barMuted.blue(), 120));
    }
    p.restore();
}

void ReadingWindow::setNovelChapter(int chapter, double fraction, bool save)
{
    if (!m_novel.isOpen() || m_novel.chapterCount() <= 0)
        return;
    chapter = qBound(0, chapter, m_novel.chapterCount() - 1);
    m_chapter = chapter;
    m_docDirty = true;
    rebuildNovelDoc(false);
    m_scrollY = qBound(0.0, qBound(0.0, fraction, 1.0) * m_docMaxScroll, m_docMaxScroll);
    if (m_tocOpen)
        scrollTocToChapter();
    if (save)
        markProgressDirty();
    rebuildHits();
    update();
}

void ReadingWindow::novelScrollBy(double delta)
{
    if (!m_novel.isOpen() || delta == 0.0)
        return;
    ensureNovelDoc();
    double target = m_scrollY + delta;
    if (delta > 0.0 && target > m_docMaxScroll + 0.5) {
        if (m_chapter + 1 < m_novel.chapterCount()) {
            setNovelChapter(m_chapter + 1, 0.0, true);
            return;
        }
        target = m_docMaxScroll;
    } else if (delta < 0.0 && target < -0.5) {
        if (m_chapter > 0) {
            setNovelChapter(m_chapter - 1, 1.0, true);
            return;
        }
        target = 0.0;
    }
    m_scrollY = qBound(0.0, target, m_docMaxScroll);
    markProgressDirty();
    update();
}

void ReadingWindow::novelPageStep(bool forward)
{
    if (!m_novel.isOpen())
        return;
    ensureNovelDoc();
    const double page = qMax(80.0, m_stageRect.height() * 0.88);
    novelScrollBy(forward ? page : -page);
}

void ReadingWindow::setNovelFont(int px)
{
    const int v = qBound(AppSettings::kMinNovelFontSize, px, AppSettings::kMaxNovelFontSize);
    if (v == m_novelFontPx)
        return;
    m_novelFontPx = v;
    if (m_settings)
        m_settings->setNovelFontSize(v);
    m_docDirty = true;
    ensureNovelDoc();      // 保持章内相对位置
    markProgressDirty();
    update();
}

void ReadingWindow::setNovelLineHeight(double value)
{
    value = qBound(AppSettings::kMinLineHeight, value, AppSettings::kMaxLineHeight);
    if (qAbs(value - m_novelLineHeight) < 0.001)
        return;
    m_novelLineHeight = value;
    if (m_settings)
        m_settings->setNovelLineHeight(value);
    m_docDirty = true;
    ensureNovelDoc();
    markProgressDirty();
    update();
}

void ReadingWindow::setNovelTheme(NovelTheme theme, bool persist)
{
    if (m_novelTheme == theme)
        return;
    m_novelTheme = theme;
    if (persist && m_settings) {
        m_settings->setNovelTheme(theme == NovelTheme::Sepia ? QStringLiteral("sepia")
                                  : theme == NovelTheme::Night ? QStringLiteral("night")
                                  : QStringLiteral("paper"));
    }
    m_docDirty = true;
    ensureNovelDoc();
    update();
}

// =====================================================================
// 进度 / 历史
// =====================================================================

double ReadingWindow::progressRatio() const
{
    if (!m_ready)
        return 0.0;
    if (m_isComic) {
        // 进度条按“当前这一集”的页数走，不把 5 集拼成 60 页的一条进度
        const int pc = m_comic.pageCount();
        if (pc <= 0)
            return 0.0;
        const int cur = qBound(0, m_pageIndex, pc - 1);
        const int ep = m_comic.episodeOfPage(cur);
        if (ep >= 0) {
            const int start = m_comic.firstPageOfEpisode(ep);
            const int cnt = qMax(1, m_comic.episodePageCount(ep));
            return ReaderMath::comicPercent(cur - start, cnt) / 100.0;
        }
        return ReaderMath::comicPercent(cur, pc) / 100.0;
    }
    return ReaderMath::novelPercent(m_chapter, m_novel.chapterCount(), novelFraction()) / 100.0;
}

qint64 ReadingWindow::currentChapterId() const
{
    if (m_chapter >= 0 && m_chapter < m_chapters.size())
        return m_chapters.at(m_chapter).id;
    return 0;
}

void ReadingWindow::markProgressDirty()
{
    if (m_saveTimer)
        m_saveTimer->start();
}

void ReadingWindow::saveProgressNow()
{
    if (!m_database || !m_database->isOpen() || !m_ready || m_bookId <= 0)
        return;
    ReadingProgress pr;
    pr.bookId = m_bookId;
    pr.fileId = m_fileId;
    pr.updatedAt = QDateTime::currentSecsSinceEpoch();
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        if (m_comicMode == ComicMode::Scroll) {
            ensureScrollMetrics();
            m_pageIndex = currentScrollPage();
        }
        const int cur = qBound(0, m_pageIndex, qMax(0, pc - 1));
        const int ep = m_comic.episodeOfPage(cur);
        const int epStart = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
        const int epCount = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);
        const int local = qBound(0, cur - epStart, epCount - 1);
        // pageIndex / pageCount 按“集内页号”保存，同时记录所属集 fileId 与集序号；
        // percent 仍按整本合集算，书架 / 继续阅读能看出这组合集整体读到哪了
        pr.pageIndex = local;
        pr.pageCount = epCount;
        pr.fileId = ep >= 0 ? m_comic.fileIdOfEpisode(ep) : (pc > 0 ? m_comic.fileIdOfPage(cur) : m_fileId);
        pr.chapterId = m_chapters.isEmpty() ? 0
                : (ep >= 0 && ep < m_chapters.size() ? m_chapters.at(ep).id : m_chapters.first().id);
        pr.chapterIndex = ep >= 0 ? ep : 0;
        pr.position = 0.0;
        pr.percent = ReaderMath::comicPercent(cur, pc);
        pr.finished = (comicVisibleLastPage() >= pc - 1);
    } else {
        ensureNovelDoc();
        const double frac = novelFraction();
        pr.chapterIndex = m_chapter;
        pr.chapterId = currentChapterId();
        pr.position = frac;
        pr.percent = ReaderMath::novelPercent(m_chapter, m_novel.chapterCount(), frac);
        pr.finished = (m_chapter >= m_novel.chapterCount() - 1)
                && (m_docMaxScroll <= 1.0 || m_scrollY >= m_docMaxScroll - 1.0);
    }
    QString err;
    ReadingDao(*m_database).saveProgress(pr, &err);
    if (!err.isEmpty())
        qWarning().noquote() << QStringLiteral("阅读窗口：保存阅读进度失败：%1").arg(err);
}

void ReadingWindow::addHistoryForSession()
{
    if (!m_database || !m_database->isOpen() || m_bookId <= 0)
        return;
    qint64 secs = m_sessionSeconds;
    if (secs <= 0 && m_openedAt.isValid() && m_openedAt.elapsed() >= 300)
        secs = 1;      // 打开过至少一小会儿：记 1 秒，保证阅读历史 / 统计里能看到这次阅读
    if (secs <= 0)
        return;

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    HistoryEntry e;
    e.bookId = m_bookId;
    e.startedAt = now - secs;
    e.endedAt = now;
    e.durationSeconds = secs;
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        const int page = qBound(0, m_pageIndex, qMax(0, pc - 1));
        const int ep = m_comic.episodeOfPage(page);
        if (ep >= 0) {
            const int epStart = m_comic.firstPageOfEpisode(ep);
            const int local = qBound(0, page - epStart, qMax(1, m_comic.episodePageCount(ep)) - 1);
            e.detail = m_comic.episodeCount() > 1
                    ? QStringLiteral("第 %1 集 · 第 %2 页").arg(ep + 1).arg(local + 1)
                    : (pc > 0 ? QStringLiteral("第 %1 页").arg(local + 1) : QStringLiteral("漫画"));
        } else {
            e.detail = pc > 0 ? QStringLiteral("第 %1 页").arg(page + 1) : QStringLiteral("漫画");
        }
        e.percent = ReaderMath::comicPercent(page, pc);
    } else {
        QString t = m_novel.chapterTitle(m_chapter);
        if (t.size() > 16)
            t = t.left(15) + QStringLiteral("…");
        e.detail = QStringLiteral("第 %1 章 · %2").arg(m_chapter + 1).arg(t);
        e.percent = ReaderMath::novelPercent(m_chapter, m_novel.chapterCount(), novelFraction());
    }
    ReadingDao dao(*m_database);
    QString err;
    dao.addHistory(e, &err);
    if (!err.isEmpty()) {
        qWarning().noquote() << QStringLiteral("阅读窗口：写入阅读历史失败：%1").arg(err);
        return;
    }
    dao.pruneHistory(m_settings ? m_settings->historyLimit() : 1000);
}

// =====================================================================
// 交互：激活 / 跳转 / 悬停
// =====================================================================

void ReadingWindow::seekToRatio(double ratio)
{
    if (!m_ready)
        return;
    ratio = qBound(0.0, ratio, 1.0);
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        if (pc <= 0)
            return;
        const int cur = qBound(0, m_pageIndex, pc - 1);
        const int ep = m_comic.episodeOfPage(cur);
        const int start = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
        const int cnt = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);
        const int target = start + qBound(0, int(std::floor(ratio * cnt)), cnt - 1);
        if (m_comicMode == ComicMode::Scroll) {
            ensureScrollMetrics();
            centerScrollOnPage(target);
            markProgressDirty();
            update();
            schedulePreload();
        } else {
            setComicPage(target, true);
        }
    } else {
        const int cc = m_novel.chapterCount();
        if (cc <= 0)
            return;
        const double pos = ratio * cc;
        const int ch = qBound(0, int(std::floor(pos)), cc - 1);
        const double frac = qBound(0.0, pos - ch, 1.0);
        setNovelChapter(ch, frac, true);
    }
}

void ReadingWindow::seekFromSliderX(double x)
{
    if (m_progressRect.width() <= 1.0)
        return;
    seekToRatio((x - m_progressRect.left()) / m_progressRect.width());
}

void ReadingWindow::setHover(HitKind kind, int arg)
{
    if (m_hoverKind == kind && m_hoverArg == arg)
        return;
    m_hoverKind = kind;
    m_hoverArg = arg;
    update();
}

// =====================================================================
// 浮层：显示 / 隐藏 / 设置面板 / 目录
// =====================================================================

void ReadingWindow::showChrome()
{
    if (!m_ready || m_tocOpen)
        return;
    if (!m_chromeVisible) {
        m_chromeVisible = true;
        rebuildHits();
        update();
    }
    scheduleChromeHide();
}

void ReadingWindow::hideChrome()
{
    if (!m_ready || !m_chromeVisible || m_settingsOpen || m_tocOpen)
        return;
    m_chromeVisible = false;
    m_hoverKind = HitKind::None;
    m_hoverArg = -1;
    m_pressedKind = HitKind::None;
    m_pressedArg = -1;
    m_draggingSlider = false;
    rebuildHits();
    update();
}

void ReadingWindow::scheduleChromeHide()
{
    if (!m_chromeTimer)
        return;
    if (m_settingsOpen) {
        m_chromeTimer->stop();
        return;
    }
    m_chromeTimer->start(kChromeHideMs);
}

void ReadingWindow::toggleChrome()
{
    if (!m_ready || m_tocOpen)
        return;
    if (m_chromeVisible) {
        m_settingsOpen = false;
        m_chromeVisible = false;
        if (m_chromeTimer)
            m_chromeTimer->stop();
        m_hoverKind = HitKind::None;
        m_hoverArg = -1;
        m_draggingSlider = false;
        rebuildHits();
        update();
    } else {
        showChrome();
    }
}

void ReadingWindow::toggleSettings()
{
    if (!m_ready)
        return;
    m_settingsOpen = !m_settingsOpen;
    if (m_settingsOpen) {
        m_chromeVisible = true;
        if (m_chromeTimer)
            m_chromeTimer->stop();
    } else {
        scheduleChromeHide();
    }
    rebuildHits();
    update();
}

void ReadingWindow::closeToc()
{
    if (!m_tocOpen)
        return;
    m_tocOpen = false;
    m_tocScroll = 0;
    rebuildHits();
    update();
}

void ReadingWindow::activateHit(const Hit &hit)
{
    switch (hit.kind) {
    case HitKind::Minimize:
        showMinimized();
        break;
    case HitKind::Maximize:
        toggleMaximized();
        break;
    case HitKind::Close:
        close();
        break;
    case HitKind::Settings:
        toggleSettings();
        break;
    case HitKind::Toc:
        if (!m_isComic) {
            if (m_tocOpen) {
                closeToc();
            } else {
                m_tocOpen = true;
                m_settingsOpen = false;
                m_chromeVisible = false;
                if (m_chromeTimer)
                    m_chromeTimer->stop();
                scrollTocToChapter();
                rebuildHits();
                update();
            }
        }
        break;
    case HitKind::ModeSingle:
        setComicMode(ComicMode::Single, true);
        break;
    case HitKind::ModeDouble:
        setComicMode(ComicMode::Double, true);
        break;
    case HitKind::ModeScroll:
        setComicMode(ComicMode::Scroll, true);
        break;
    case HitKind::ZoomOut:
        setComicZoom(m_zoom / 1.15);
        break;
    case HitKind::ZoomReset:
        setComicZoom(1.0);
        break;
    case HitKind::ZoomIn:
        setComicZoom(m_zoom * 1.15);
        break;
    case HitKind::PageGap: {
        const int idx = qBound(0, hit.arg, 3);
        setComicPageGap(kGapPresets[idx]);
        break;
    }
    case HitKind::ThemePaper:
        setNovelTheme(NovelTheme::Paper, true);
        break;
    case HitKind::ThemeSepia:
        setNovelTheme(NovelTheme::Sepia, true);
        break;
    case HitKind::ThemeNight:
        setNovelTheme(NovelTheme::Night, true);
        break;
    case HitKind::FontDown:
        setNovelFont(m_novelFontPx - 2);
        break;
    case HitKind::FontUp:
        setNovelFont(m_novelFontPx + 2);
        break;
    case HitKind::LineHeight: {
        const double presets[3] = {1.4, 1.8, 2.2};
        setNovelLineHeight(presets[qBound(0, hit.arg, 2)]);
        break;
    }
    case HitKind::TocRow:
        setNovelChapter(hit.arg, 0.0, true);
        closeToc();
        break;
    case HitKind::ProgressTrack:
    default:
        break;
    }
}

// =====================================================================
// 窗口操作
// =====================================================================

void ReadingWindow::toggleMaximized()
{
    if (isFullScreen())
        toggleFullscreen();
    if (isMaximized()) {
        showNormal();
    } else {
        if (!windowZoomed())
            m_normalGeometry = geometry();
        showMaximized();
    }
}

void ReadingWindow::toggleFullscreen()
{
    if (isFullScreen()) {
        showNormal();
        if (m_normalGeometry.isValid())
            setGeometry(m_normalGeometry);
    } else {
        if (!windowZoomed())
            m_normalGeometry = geometry();
        showFullScreen();
    }
}

void ReadingWindow::beginWindowDrag()
{
    QWindow *wh = windowHandle();
    if (!wh)
        return;
    if (windowZoomed()) {
        // 最大化 / 全屏时拖顶栏：先还原到上次的普通大小，让光标仍落在可见顶栏的同一相对位置
        const QPointF cur = QCursor::pos();
        QRect ng = m_normalGeometry.isValid() ? m_normalGeometry : QRect(0, 0, 1180 + 2 * kShadowMargin, 800 + 2 * kShadowMargin);
        const double newCardW = qMax(200.0, ng.width() - 2.0 * kShadowMargin);
        const double newCardH = qMax(150.0, ng.height() - 2.0 * kShadowMargin);
        const double relX = m_cardRect.width() > 0.0 ? (cur.x() - m_cardRect.left()) / m_cardRect.width() : 0.5;
        const double offY = cur.y() - m_cardRect.top();
        const int cardL = qRound(cur.x() - relX * newCardW);
        const int cardT = qRound(cur.y() - offY);
        setWindowState(Qt::WindowNoState);
        setGeometry(cardL - kShadowMargin, cardT - kShadowMargin,
                    int(newCardW) + 2 * kShadowMargin, int(newCardH) + 2 * kShadowMargin);
        updateCardGeometry();
        relayout();
        wh = windowHandle();
        if (!wh)
            return;
    }
    wh->startSystemMove();
}

// =====================================================================
// 事件
// =====================================================================

void ReadingWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!windowZoomed())
        m_normalGeometry = geometry();
    m_docDirty = true;      // 正文列宽可能变了，下次绘制时按新宽度重新排版
    relayout();
    update();
}

void ReadingWindow::moveEvent(QMoveEvent *event)
{
    QWidget::moveEvent(event);
    if (!windowZoomed())
        m_normalGeometry = geometry();
}

void ReadingWindow::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        relayout();
        update();
    }
}

void ReadingWindow::closeEvent(QCloseEvent *event)
{
    if (m_saveTimer)
        m_saveTimer->stop();
    if (m_tickTimer)
        m_tickTimer->stop();
    if (m_ready) {
        saveProgressNow();
        addHistoryForSession();
    }
    event->accept();
    if (!m_closedNotified) {
        m_closedNotified = true;
        emit closed(m_bookId);
    }
}

void ReadingWindow::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_Escape) {
        if (m_ready && m_settingsOpen) {
            toggleSettings();
        } else if (m_ready && !m_isComic && m_tocOpen) {
            closeToc();
        } else if (isFullScreen()) {
            toggleFullscreen();
        } else {
            close();
        }
        event->accept();
        return;
    }
    if (key == Qt::Key_F11) {
        toggleFullscreen();
        event->accept();
        return;
    }
    if (!m_ready) {
        QWidget::keyPressEvent(event);
        return;
    }

    if (m_isComic) {
        const int pc = m_comic.pageCount();
        switch (key) {
        case Qt::Key_Left:
        case Qt::Key_PageUp:
        case Qt::Key_A:
            prevComicStep();
            break;
        case Qt::Key_Right:
        case Qt::Key_PageDown:
        case Qt::Key_Space:
        case Qt::Key_D:
            nextComicStep();
            break;
        case Qt::Key_Home:
            if (pc > 0) {
                if (m_comicMode == ComicMode::Scroll) {
                    ensureScrollMetrics();
                    m_scrollY = 0.0;
                    m_pageIndex = currentScrollPage();
                    markProgressDirty();
                    update();
                } else {
                    setComicPage(0, true);
                }
            }
            break;
        case Qt::Key_End:
            if (pc > 0) {
                if (m_comicMode == ComicMode::Scroll) {
                    ensureScrollMetrics();
                    m_scrollY = m_scrollTops.value(pc - 1, 0.0);
                    clampScroll();
                    m_pageIndex = currentScrollPage();
                    markProgressDirty();
                    update();
                } else {
                    setComicPage(pc - 1, true);
                }
            }
            break;
        case Qt::Key_F1:
            setComicMode(ComicMode::Single, true);
            break;
        case Qt::Key_F2:
            setComicMode(ComicMode::Double, true);
            break;
        case Qt::Key_F3:
            setComicMode(ComicMode::Scroll, true);
            break;
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            setComicZoom(m_zoom * 1.15);
            break;
        case Qt::Key_Minus:
            setComicZoom(m_zoom / 1.15);
            break;
        case Qt::Key_0:
            setComicZoom(1.0);
            break;
        default:
            QWidget::keyPressEvent(event);
            return;
        }
        event->accept();
        return;
    }

    // ---- 小说 ----
    switch (key) {
    case Qt::Key_Left:
    case Qt::Key_PageUp:
    case Qt::Key_Up:
        novelPageStep(false);
        break;
    case Qt::Key_Right:
    case Qt::Key_PageDown:
    case Qt::Key_Down:
    case Qt::Key_Space:
        novelPageStep(true);
        break;
    case Qt::Key_Home:
        ensureNovelDoc();
        m_scrollY = 0.0;
        markProgressDirty();
        update();
        break;
    case Qt::Key_End:
        ensureNovelDoc();
        m_scrollY = m_docMaxScroll;
        markProgressDirty();
        update();
        break;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        setNovelFont(m_novelFontPx + 2);
        break;
    case Qt::Key_Minus:
        setNovelFont(m_novelFontPx - 2);
        break;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
    event->accept();
}

void ReadingWindow::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPointF pos = event->position();
    m_mousePos = pos;
    rebuildHits();

    if (const Hit *h = hitAt(pos)) {
        m_pressedKind = h->kind;
        m_pressedArg = h->arg;
        if (h->kind == HitKind::ProgressTrack) {
            m_draggingSlider = true;
            seekFromSliderX(pos.x());
        }
        update();
        return;
    }

    // 目录开着：点抽屉外面就关掉
    if (m_ready && !m_isComic && m_tocOpen) {
        if (!m_tocRect.contains(pos))
            closeToc();
        return;
    }

    const Qt::Edges edges = edgesAt(pos);
    if (edges) {
        if (QWindow *wh = windowHandle())
            wh->startSystemResize(edges);
        return;
    }

    // 浮层露出来时：顶条（非按钮处）拖动窗口，底条 / 面板空白处不翻页
    if (m_ready && m_chromeVisible) {
        if (m_settingsOpen && m_panelRect.contains(pos))
            return;
        if (m_topBarRect.contains(pos)) {
            beginWindowDrag();
            return;
        }
        if (m_bottomBarRect.contains(pos)) {
            scheduleChromeHide();
            return;
        }
    }

    if (m_stageRect.contains(pos) && m_ready) {
        m_stagePressed = true;
        m_stagePanning = false;
        m_stagePressPos = pos;
        m_stagePressPan = m_pan;
        m_stagePressScrollPanX = m_scrollPanX;
    }
}

void ReadingWindow::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    m_mousePos = pos;

    if (m_draggingSlider) {
        seekFromSliderX(pos.x());
        update();
        return;
    }

    if (m_stagePressed && m_isComic) {
        const QPointF d = pos - m_stagePressPos;
        if (!m_stagePanning && (qAbs(d.x()) > 5.0 || qAbs(d.y()) > 5.0))
            m_stagePanning = true;
        if (m_stagePanning) {
            if (m_comicMode == ComicMode::Scroll) {
                ensureScrollMetrics();
                const double maxPan = qMax(0.0, m_scrollDisplayW - m_stageRect.width());
                m_scrollPanX = qBound(0.0, m_stagePressScrollPanX - d.x(), maxPan);
            } else {
                m_pan = m_stagePressPan + d;
                clampPan();
            }
            update();
        }
        return;
    }

    // 鼠标靠近顶边 / 底边 → 浮层出现；停在中部就开始倒计时
    if (m_ready && !m_tocOpen) {
        const bool inTop = pos.y() <= m_topBarRect.bottom();
        const bool inBottom = pos.y() >= m_bottomBarRect.top();
        if (inTop || inBottom) {
            showChrome();
        } else if (m_chromeVisible && !m_settingsOpen && !m_panelRect.contains(pos)) {
            scheduleChromeHide();
        }
    }

    const Hit *h = hitAt(pos);
    setHover(h ? h->kind : HitKind::None, h ? h->arg : -1);
    if (h && h->kind == HitKind::ProgressTrack)
        update();      // 鼠标沿进度条移动时，预览气泡跟着走

    const Qt::Edges edges = edgesAt(pos);
    if (h)
        setCursor(Qt::PointingHandCursor);
    else if (edges)
        setCursor(cursorForEdges(edges));
    else
        setCursor(Qt::ArrowCursor);
}

void ReadingWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    const QPointF pos = event->position();

    if (m_draggingSlider) {
        m_draggingSlider = false;
        update();
        return;
    }

    if (m_pressedKind != HitKind::None) {
        const HitKind kind = m_pressedKind;
        const int arg = m_pressedArg;
        m_pressedKind = HitKind::None;
        m_pressedArg = -1;
        const Hit *h = hitAt(pos);
        if (h && h->kind == kind && h->arg == arg) {
            const Hit copy = *h;
            activateHit(copy);
        }
        update();
        return;
    }

    if (m_stagePressed) {
        const bool panned = m_stagePanning;
        m_stagePressed = false;
        m_stagePanning = false;
        if (panned || !m_stageRect.contains(pos))
            return;
        if (!m_isComic && m_tocOpen)
            return;
        const double rel = (pos.x() - m_stageRect.left()) / qMax(1.0, m_stageRect.width());
        if (rel < 0.28) {
            if (m_isComic) {
                if (m_comicMode != ComicMode::Scroll)
                    prevComicStep();
            } else {
                novelPageStep(false);
            }
            if (m_chromeVisible)
                scheduleChromeHide();
        } else if (rel > 0.72) {
            if (m_isComic) {
                if (m_comicMode != ComicMode::Scroll)
                    nextComicStep();
            } else {
                novelPageStep(true);
            }
            if (m_chromeVisible)
                scheduleChromeHide();
        } else {
            toggleChrome();     // 画面中间点一下：显示 / 收起浮层（也能收起设置面板）
        }
    }
}

void ReadingWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseDoubleClickEvent(event);
        return;
    }
    const QPointF pos = event->position();
    if (hitAt(pos))
        return;
    if (m_ready && m_chromeVisible && m_topBarRect.contains(pos))
        toggleMaximized();
}

void ReadingWindow::wheelEvent(QWheelEvent *event)
{
    if (!m_ready) {
        event->ignore();
        return;
    }
    const QPointF pos = event->position();
    const int dy = event->angleDelta().y();

    if (event->modifiers() & Qt::ControlModifier) {
        if (dy != 0) {
            if (m_isComic)
                setComicZoom(m_zoom * (dy > 0 ? 1.12 : 1.0 / 1.12));
            else
                setNovelFont(m_novelFontPx + (dy > 0 ? 2 : -2));
        }
        event->accept();
        return;
    }

    if (m_isComic) {
        if (m_comicMode == ComicMode::Scroll) {
            if (dy != 0.0)
                scrollComicBy(-dy / 120.0 * 120.0);
            event->accept();
            return;
        }
        m_wheelAccum += dy;
        while (m_wheelAccum >= 120) {
            m_wheelAccum -= 120;
            prevComicStep();
        }
        while (m_wheelAccum <= -120) {
            m_wheelAccum += 120;
            nextComicStep();
        }
        event->accept();
        return;
    }

    // 小说
    if (m_tocOpen) {
        if (m_tocRect.contains(pos)) {
            if (dy != 0)
                scrollTocBy(-dy / 120.0 * 90.0);
        }
        event->accept();
        return;
    }
    if (dy != 0)
        novelScrollBy(-dy / 120.0 * 110.0);
    event->accept();
}

void ReadingWindow::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    setHover(HitKind::None, -1);
    setCursor(Qt::ArrowCursor);
    if (m_chromeVisible && !m_settingsOpen && !m_tocOpen && m_chromeTimer)
        m_chromeTimer->start(500);
}
