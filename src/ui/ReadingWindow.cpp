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
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QThreadPool>
#include <QWheelEvent>
#include <QWindow>
#include <QtConcurrent>
#include <QtMath>

#include <cmath>
#include <thread>
#include "L10n.h"

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace {

constexpr int kShadowMargin = 18;      // 四周留给自绘阴影的透明边距（逻辑像素，与主窗口一致）
constexpr int kCornerRadius = 10;
constexpr int kTopChromeH = 56;        // 浮层顶条（含底部渐隐余量）
constexpr int kBottomChromeH = 64;     // 浮层底条
constexpr int kChromeHideMs = 2600;    // 浮层无操作多久后自动隐藏
constexpr int kChromeLeaveMs = 420;    // 指针离开浮层回到画面 / 翻页时，浮层多快收起
constexpr int kChromeHotZoneH = 28;    // 浮层隐藏时，鼠标抵达顶 / 底边缘多深才唤出浮层
constexpr int kFlipMs = 90;             // 相邻页：很短的原位交叉淡入，几乎不拖影
constexpr int kJumpMs = 160;            // 跨页大跳：同样原位淡入，只比相邻翻页稍慢一点
constexpr int kWaitHintDelayMs = 140;   // 远页解码超过这个时间才显示「载入中」，避免瞬时闪烁
constexpr int kThumbHoverDelayMs = 130; // 进度条悬停多久后弹出缩略图预览（拖动时立即出现）
constexpr int kSpreadCacheLimit = 6;    // 单页 / 双页跨页缓存（含前后相邻预加载）
constexpr int kScrollScaledLimit = 10;  // 卷轴模式页面缓存条数
constexpr int kThumbCacheLimit = 24;    // 进度条缩略图 LRU 缓存
constexpr double kPreviewMaxW = 208.0;  // 缩略图预览最大逻辑宽度
constexpr double kPreviewMaxH = 148.0;  // 缩略图预览最大逻辑高度
constexpr int kSmoothIntervalMs = 16;  // 平滑滚动刷新间隔（约 60fps）
constexpr int kPixelTurnThreshold = 90; // 高精度滚轮 / 触控板累计多少像素翻一页
// 画面不再留四周白边（上下 / 左右都贴满窗口）；双页与卷轴的页间距（中间缝隙）由设置面板控制，默认 0
constexpr int kGapPresets[4] = {0, 8, 16, 24};
constexpr double kMinZoom = 0.4;
constexpr double kMaxZoom = 4.0;
constexpr int kTocHeaderH = 64;
constexpr double kTocRowH = 44.0;
constexpr double kTocWidth = 320.0;
constexpr double kNovelTopPad = 64.0;
constexpr double kNovelBottomPad = 66.0;
constexpr double kEpisodeRowH = 42.0;
constexpr double kEpisodeHeaderH = 46.0;
constexpr double kEpisodePanelW = 326.0;
const QString kStageBgPresets[4] = {
    QStringLiteral("#2b2723"), QStringLiteral("#000000"),
    QStringLiteral("#f4f0e6"), QStringLiteral("#e8d9bd")
};
const char *const kStageBgNames[4] = {"墨黑", "纯黑", "纸白", "米黄"};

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
    p.drawText(rect, Qt::AlignCenter, L10n::ui(QStringLiteral("第 %1 页无法显示")).arg(page + 1));
    p.restore();
}

QColor readingToneColor(const QColor &src, int brightnessPct, int contrastPct)
{
    const double b = brightnessPct / 100.0;
    const double c = contrastPct / 100.0;
    auto ch = [b, c](int v) {
        const double x = ((double(v) / 255.0 - 0.5) * c + 0.5) * b * 255.0;
        return qBound(0, qRound(x), 255);
    };
    return QColor(ch(src.red()), ch(src.green()), ch(src.blue()), src.alpha());
}

// 漫画页亮度 / 对比度：用 256 项 LUT 扫一遍像素即可，缩略后的页面通常不到 1MP，拖动调节也跟得上
QImage applyReadingTone(const QImage &src, int brightnessPct, int contrastPct, const QColor &stageBg)
{
    if (src.isNull())
        return src;
    if (brightnessPct == 100 && contrastPct == 100)
        return src;
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    uchar lut[256];
    const double b = brightnessPct / 100.0;
    const double c = contrastPct / 100.0;
    for (int i = 0; i < 256; ++i) {
        const double x = ((i / 255.0 - 0.5) * c + 0.5) * b * 255.0;
        lut[i] = uchar(qBound(0, qRound(x), 255));
    }
    const int w = out.width();
    const int h = out.height();
    const QRgb bg = qRgb(stageBg.red(), stageBg.green(), stageBg.blue());
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb px = line[x];
            const int a = qAlpha(px);
            if (a == 0) {
                line[x] = qRgb(qRed(bg), qGreen(bg), qBlue(bg));
                continue;
            }
            int r = lut[qRed(px)], g = lut[qGreen(px)], bl = lut[qBlue(px)];
            if (a < 255) {
                r = (r * a + qRed(bg) * (255 - a)) / 255;
                g = (g * a + qGreen(bg) * (255 - a)) / 255;
                bl = (bl * a + qBlue(bg) * (255 - a)) / 255;
            }
            line[x] = qRgb(r, g, bl);
        }
    }
    return out;
}

} // namespace

ReadingWindow::ReadingWindow(Database *database, AppSettings *settings, QWidget *parent)
    : QWidget(parent)
    , m_database(database)
    , m_settings(settings)
{
    setWindowTitle(L10n::ui(QStringLiteral("墨卷阅读")));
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

    // 顶栏时间 / 电量：每 15 秒刷新一次（电量变化不频繁，又不会让分钟显示过时）
    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(15000);
    connect(m_clockTimer, &QTimer::timeout, this, [this] {
        if (m_ready && m_chromeVisible && !m_slackMode)
            update();
    });
    m_clockTimer->start();

    // 翻页过渡动画：固定 16ms 刷新，按真实流逝时间算进度，掉帧也不会变慢
    m_flipTimer = new QTimer(this);
    m_flipTimer->setTimerType(Qt::PreciseTimer);
    m_flipTimer->setInterval(16);
    connect(m_flipTimer, &QTimer::timeout, this, &ReadingWindow::tickFlipAnimation);

    // 后台渲染池：前台（当前页 / 可见页）2 线程，预加载与缩略图各 1 线程；
    // 把解压 / 解码 / 平滑缩放 / 调色全部移出 GUI 线程，翻页动画与拖动进度条才不会被一页大图卡住
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    m_taskEpoch = std::make_shared<std::atomic<quint64>>(0);
    m_renderPool = new QThreadPool(this);
    m_renderPool->setMaxThreadCount(2);
    m_preloadPool = new QThreadPool(this);
    m_preloadPool->setMaxThreadCount(1);
    m_thumbPool = new QThreadPool(this);
    m_thumbPool->setMaxThreadCount(1);

    m_waitHintTimer = new QTimer(this);
    m_waitHintTimer->setSingleShot(true);
    m_waitHintTimer->setInterval(kWaitHintDelayMs);
    connect(m_waitHintTimer, &QTimer::timeout, this, [this] {
        if (!m_ready || !m_isComic || m_comicMode == ComicMode::Scroll)
            return;
        const int cur = canonicalSpreadStart(m_pageIndex);
        if (!spreadReady(cur) && !spreadPreviewReady(cur))
            m_showWaitHint = true;
        update();
    });

    // 切页等待时的中央转圈：只在真正显示载入指示时运行，16ms 刷新一帧角度
    m_spinTimer = new QTimer(this);
    m_spinTimer->setTimerType(Qt::PreciseTimer);
    m_spinTimer->setInterval(16);
    connect(m_spinTimer, &QTimer::timeout, this, [this] {
        if (!m_ready || !m_isComic || m_comicMode == ComicMode::Scroll) {
            m_spinTimer->stop();
            return;
        }
        update();
    });

    m_thumbHoverTimer = new QTimer(this);
    m_thumbHoverTimer->setSingleShot(true);
    m_thumbHoverTimer->setInterval(kThumbHoverDelayMs);
    connect(m_thumbHoverTimer, &QTimer::timeout, this, [this] {
        if (!m_ready || !m_isComic || m_draggingSlider || !m_chromeVisible
                || m_hoverKind != HitKind::ProgressTrack)
            return;
        m_thumbHoverActive = true;
        ensureThumbPreview(progressHoverRatio());
        update();
    });

    // 设置面板滑条（缩放 / 页间距）拖动停顿后提交一次后台重渲染；旧帧一直留作过渡，避免闪屏
    m_settingCommitTimer = new QTimer(this);
    m_settingCommitTimer->setSingleShot(true);
    m_settingCommitTimer->setInterval(90);
    connect(m_settingCommitTimer, &QTimer::timeout, this, [this] {
        if (!m_settingSliderDragging || !m_geometryDirtyWhileDrag)
            return;
        commitGeometrySetting(false);
    });

    // 小说正文 / 漫画卷轴的平滑滚动
    m_scrollTimer = new QTimer(this);
    m_scrollTimer->setTimerType(Qt::PreciseTimer);
    m_scrollTimer->setInterval(kSmoothIntervalMs);
    connect(m_scrollTimer, &QTimer::timeout, this, &ReadingWindow::tickSmoothScroll);

    // 模式切换过渡底图淡出（仅淡出阶段跑 16ms 定时器）
    m_modeGhostTimer = new QTimer(this);
    m_modeGhostTimer->setTimerType(Qt::PreciseTimer);
    m_modeGhostTimer->setInterval(16);
    connect(m_modeGhostTimer, &QTimer::timeout, this, [this] {
        if (!m_modeGhostActive || !m_modeGhostReleasing) {
            m_modeGhostTimer->stop();
            return;
        }
        update();
    });

    // 自动翻页：按设置的秒数循环；关闭时停住
    m_autoTimer = new QTimer(this);
    connect(m_autoTimer, &QTimer::timeout, this, [this] {
        if (!m_ready || m_slackMode || m_tocOpen || m_jumpOpen || m_settingsOpen || m_episodeMenuOpen)
            return;
        if (m_isComic) {
            if (m_comicMode == ComicMode::Scroll)
                scrollComicBy(m_stageRect.height() * 0.86);
            else
                nextComicStep();
        } else {
            novelPageStep(true);
        }
    });

    if (m_settings) {
        m_readingBrightness = m_settings->readingBrightness();
        m_readingContrast = m_settings->readingContrast();
        m_stageBgColor = m_settings->readingStageBg();
        m_autoTurnSec = m_settings->autoTurnSeconds();
    }
}

ReadingWindow::~ReadingWindow()
{
    releaseRenderPools();
}

void ReadingWindow::releaseRenderPools()
{
    // QThreadPool 析构会阻塞等待所有任务结束；关窗时若还在解码大图 / 预加载几页，
    // 直接析构会把 GUI 线程卡住数秒（表现为关闭后点「继续阅读」无响应）。
    // 这里置取消标记、丢掉还没开始的任务，并把线程池交给后台清理线程等待收尾，GUI 立即返回。
    if (m_cancelFlag)
        m_cancelFlag->store(true);
    QList<QThreadPool *> pools;
    auto takePool = [&pools](QThreadPool *&pool) {
        if (!pool)
            return;
        pool->setParent(nullptr);
        pool->clear();
        pools.append(pool);
        pool = nullptr;
    };
    takePool(m_renderPool);
    takePool(m_preloadPool);
    takePool(m_thumbPool);
    if (pools.isEmpty())
        return;
    std::thread([pools]() {
        for (QThreadPool *pool : pools) {
            pool->waitForDone();
            delete pool;
        }
    }).detach();
}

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
        return fail(L10n::ui(QStringLiteral("书库数据库未打开")));

    const std::optional<Book> book = BookDao(*m_database).findById(bookId);
    if (!book)
        return fail(L10n::ui(QStringLiteral("找不到这本书（可能已被移出书库）")));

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
        return fail(L10n::ui(QStringLiteral("这本书没有可读取的文件记录")));
    if (!isComicBook && (readable->path.trimmed().isEmpty() || !QFileInfo::exists(readable->path)))
        return fail(L10n::ui(QStringLiteral("文件丢失（丢失前的存储位置：%1）。请到简介页点「重新检测」或「更改存储位置…」"))
                    .arg(readable->path.trimmed().isEmpty() ? L10n::ui(QStringLiteral("（空）"))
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
            return fail(L10n::ui(QStringLiteral("文件丢失（丢失前的存储位置：%1）。请到简介页点「重新检测」或「更改存储位置…」"))
                        .arg(first.path.trimmed().isEmpty() ? L10n::ui(QStringLiteral("（空）"))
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
        m_adPages.clear();
        if (m_database && m_database->isOpen())
            m_adPages = ReadingDao(*m_database).adPages(bookId);
        // 交给后台线程的是只读副本：ComicDocument / ZipArchive 的读取方法都是 const 且每次调用独立开文件
        m_renderSeries = std::make_shared<const ComicSeries>(m_comic);
    } else {
        if (!m_novel.open(*readable, &openErr))
            return fail(openErr);
        m_adPages.clear();
        m_renderSeries.reset();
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
    m_readingBrightness = m_settings ? qBound(AppSettings::kMinReadingBrightness, m_settings->readingBrightness(),
                                              AppSettings::kMaxReadingBrightness) : 100;
    m_readingContrast = m_settings ? qBound(AppSettings::kMinReadingContrast, m_settings->readingContrast(),
                                            AppSettings::kMaxReadingContrast) : 100;
    m_stageBgColor = m_settings ? m_settings->readingStageBg() : QColor(0x2b, 0x27, 0x23);
    m_autoTurnSec = m_settings ? m_settings->autoTurnSeconds() : 0;
    m_zoom = 1.0;
    m_pan = QPointF();
    m_scrollPanX = 0.0;
    m_scrollY = 0.0;
    m_wheelAccum = 0;
    m_wheelPixelAccum = 0;
    m_draggingSlider = false;
    m_sliderDragRatio = 0.0;
    m_settingSliderDragging = false;
    m_activeSettingSlider = -1;
    m_geometryDirtyWhileDrag = false;
    if (m_settingCommitTimer)
        m_settingCommitTimer->stop();
    stopSmoothScroll();
    stopFlipAnimation();
    resetComicRendering();
    m_scrollMetricsDirty = true;
    m_pageSizes.clear();
    m_scrollTops.clear();
    m_scrollHeights.clear();
    m_scrollTotalH = 0.0;
    m_scrollDisplayW = 0.0;
    m_failedPages.clear();
    m_pagedShownStart = -1;
    m_showWaitHint = false;
    if (m_waitHintTimer)
        m_waitHintTimer->stop();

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
    m_episodeMenuOpen = false;
    m_episodeScroll = 0;
    m_slackMode = false;
    m_jumpOpen = false;
    m_jumpBuffer.clear();
    m_chromeVisible = true;      // 刚打开先亮一下浮层，操作提示看得见，静止 2.6 秒后自己收起来
    m_chromeHotEdge = false;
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
    setWindowTitle(L10n::ui(QStringLiteral("《%1》 · 墨卷阅读")).arg(m_book.title));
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
        m_smoothScrollTarget = m_scrollY;
        m_smoothScrollActive = false;
    }
    rebuildHits();
    update();
    restartAutoTimer();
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
        clearModeGhost();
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
    const QRectF prevProgress = m_progressRect;
    m_progressRect = QRectF();
    m_progressHitRect = QRectF();
    m_panelRect = QRectF();
    m_episodeRect = QRectF();
    if (m_cardRect.isEmpty())
        return;
    // 摸鱼伪装 / 页码跳转输入时，底下所有控件都不响应鼠标；
    // 跳页浮层下方仍画着浮层底条，保留进度条几何，避免左侧信息宽度被压扁、进度条消失
    if (m_slackMode || m_jumpOpen) {
        if (m_jumpOpen)
            m_progressRect = prevProgress;
        return;
    }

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
    const qreal chipY = cy - 15.0;
    qreal right = m_cardRect.right() - 16.0;

    if (m_isComic) {
        right -= 36.0;
        m_hits.append({QRectF(right, btnY, 36.0, 36.0), HitKind::Settings, -1});
        // 多集漫画：底部浮层直接给「第 N / M 集 ▾」选集入口
        if (m_comic.episodeCount() > 1) {
            right -= 8.0;
            right -= 110.0;
            m_hits.append({QRectF(right, chipY, 110.0, 30.0), HitKind::EpisodeMenu, -1});
        }
        right -= 8.0;
        right -= 58.0;
        m_hits.append({QRectF(right, chipY, 58.0, 30.0), HitKind::SlackMode, -1});
    } else {
        right -= 36.0;
        m_hits.append({QRectF(right, btnY, 36.0, 36.0), HitKind::Settings, -1});
        right -= 6.0 + 36.0;
        m_hits.append({QRectF(right, btnY, 36.0, 36.0), HitKind::Toc, -1});
        right -= 8.0;
        right -= 58.0;
        m_hits.append({QRectF(right, chipY, 58.0, 30.0), HitKind::SlackMode, -1});
    }

    // 进度条：左侧给两行信息（页码 + 模式 / 章节名）留位置
    const qreal leftReserve = m_isComic ? (m_comic.episodeCount() > 1 ? 172.0 : 140.0) : 212.0;
    const qreal sx = m_cardRect.left() + leftReserve;
    const qreal sw = qMax(60.0, right - 14.0 - sx);
    m_progressRect = QRectF(sx, cy - 2.0, sw, 4.0);
    m_progressHitRect = QRectF(sx - 6.0, cy - 16.0, sw + 12.0, 32.0);
    m_hits.append({m_progressHitRect, HitKind::ProgressTrack, -1});

    // ---- 设置面板（贴在底条右上方）----
    if (m_settingsOpen) {
        const double pw = 380.0;
        const double ph = m_isComic ? 356.0 : 272.0;
        m_panelRect = QRectF(m_cardRect.right() - 16.0 - pw, m_bottomBarRect.top() - 6.0 - ph, pw, ph);
        const double cx = m_panelRect.left() + 16.0 + 52.0;
        auto rowY = [this](int i) { return m_panelRect.top() + 16.0 + i * 42.0; };
        const double bh = 30.0;
        auto addSlider = [&](SettingSlider id, int row) {
            const double controlW = m_panelRect.right() - 16.0 - cx;
            const double sliderW = qMax(80.0, controlW - 54.0); // 右侧留 54px 给数值标签
            m_hits.append({QRectF(cx, rowY(row), sliderW, bh), HitKind::Slider, int(id)});
        };
        auto addAutoTurn = [&](int row) {
            const int secs[4] = {0, 3, 5, 10};
            for (int i = 0; i < 4; ++i)
                m_hits.append({QRectF(cx + i * 58.0, rowY(row), 50.0, bh), HitKind::AutoTurn, secs[i]});
        };
        if (m_isComic) {
            m_hits.append({QRectF(cx, rowY(0), 58.0, bh), HitKind::ModeSingle, -1});
            m_hits.append({QRectF(cx + 62.0, rowY(0), 58.0, bh), HitKind::ModeDouble, -1});
            m_hits.append({QRectF(cx + 124.0, rowY(0), 58.0, bh), HitKind::ModeScroll, -1});
            addSlider(SettingSlider::Zoom, 1);
            addSlider(SettingSlider::PageGap, 2);
            addAutoTurn(3);
            addSlider(SettingSlider::Brightness, 4);
            addSlider(SettingSlider::Contrast, 5);
            for (int i = 0; i < 4; ++i)
                m_hits.append({QRectF(cx + i * 72.0, rowY(6), 66.0, bh), HitKind::BgColor, i});
            m_hits.append({QRectF(cx, rowY(7), 184.0, bh), HitKind::MarkAd, -1});
        } else {
            addSlider(SettingSlider::FontSize, 0);
            addSlider(SettingSlider::LineHeight, 1);
            m_hits.append({QRectF(cx, rowY(2), 74.0, bh), HitKind::ThemePaper, -1});
            m_hits.append({QRectF(cx + 80.0, rowY(2), 74.0, bh), HitKind::ThemeSepia, -1});
            m_hits.append({QRectF(cx + 160.0, rowY(2), 74.0, bh), HitKind::ThemeNight, -1});
            addAutoTurn(3);
            addSlider(SettingSlider::Brightness, 4);
            addSlider(SettingSlider::Contrast, 5);
        }
    }

    // ---- 选集弹层（贴在底条右上方，盖在设置面板同一位置；两者互斥）----
    if (m_isComic && m_episodeMenuOpen && m_comic.episodeCount() > 1) {
        const int n = m_comic.episodeCount();
        const int visibleRows = qMin(n, 6);
        const double ph = kEpisodeHeaderH + 8.0 + visibleRows * kEpisodeRowH;
        m_episodeRect = QRectF(m_cardRect.right() - 16.0 - kEpisodePanelW,
                               m_bottomBarRect.top() - 6.0 - ph, kEpisodePanelW, ph);
        const QRectF list = episodeListRect();
        const int firstRow = qMax(0, int((m_episodeScroll - 6) / kEpisodeRowH));
        for (int i = firstRow; i < n; ++i) {
            const double y = list.top() + 6.0 + i * kEpisodeRowH - m_episodeScroll;
            if (y > list.bottom())
                break;
            m_hits.append({QRectF(m_episodeRect.left() + 10.0, y, m_episodeRect.width() - 20.0,
                                  kEpisodeRowH - 6.0), HitKind::EpisodeRow, i});
        }
    }
}

ReadingWindow::Palette ReadingWindow::palette() const
{
    Palette c;
    // 纸白 + 墨色 + 赭石（应用默认外观；小说纸白主题的浮层也是这套）
    c.barBg = Theme::card();
    c.barLine = Theme::hairline();
    c.barText = Theme::ink();
    c.barMuted = Theme::muted();
    c.barHover = QColor(28, 26, 21, 16);
    c.accent = Theme::accent();
    c.accentSoft = Theme::accentSoft();
    c.accentSoftLine = QColor(0xe0, 0xc9, 0xae);
    c.accentText = QColor(0x86, 0x51, 0x27);
    c.stageBg = QColor(0x2b, 0x27, 0x23);     // 漫画舞台：暖调墨色
    c.stageText = QColor(0xf0, 0xec, 0xe2);
    c.stageMuted = QColor(0xa3, 0x9b, 0x8c);
    c.track = Theme::hairline();
    c.trackFill = Theme::accent();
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
        // 小说的浮层用当前主题的实底条；正文底色 / 文字按亮度、对比度调整
        if (m_readingBrightness != 100 || m_readingContrast != 100) {
            c.stageBg = readingToneColor(c.stageBg, m_readingBrightness, m_readingContrast);
            c.stageText = readingToneColor(c.stageText, m_readingBrightness, m_readingContrast);
            c.stageMuted = readingToneColor(c.stageMuted, m_readingBrightness, m_readingContrast);
        }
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
    c.stageBg = m_stageBgColor;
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

    if (m_slackMode) {
        syncLoadingSpinner(false);
        paintSlackCover(p);
        p.restore();
        return;
    }

    if (!m_ready) {
        paintError(p, pal);
    } else if (m_isComic) {
        p.fillRect(m_stageRect, pal.stageBg);
        paintComic(p, pal);
        if (m_modeGhostActive)
            paintModeGhost(p);
    } else {
        p.fillRect(m_stageRect, pal.stageBg);
        paintNovel(p, pal);
    }
    // 只有真正显示载入转圈时才跑 16ms 动画定时器；正常阅读 / 翻页过渡 / 模式过渡快照都不耗电
    bool spin = false;
    if (m_ready && m_isComic && m_comicMode != ComicMode::Scroll
            && !m_flipActive && !m_modeGhostActive) {
        const int cur = canonicalSpreadStart(m_pageIndex);
        if (!spreadReady(cur)) {
            const bool curEntry = m_spreadCache.contains(cur);
            const bool oldEntry = m_pagedShownStart >= 0 && m_pagedShownStart != cur
                    && m_spreadCache.contains(m_pagedShownStart);
            spin = m_showWaitHint || (!curEntry && !oldEntry);
        }
    }
    syncLoadingSpinner(spin);
    paintChrome(p, pal);
    if (m_jumpOpen)
        paintJumpOverlay(p, pal);
    if (!m_osdText.isEmpty())
        paintOsd(p);
    p.restore();
}

void ReadingWindow::showOsd(const QString &text, int ms)
{
    m_osdText = text;
    if (!m_osdTimer) {
        m_osdTimer = new QTimer(this);
        m_osdTimer->setSingleShot(true);
        connect(m_osdTimer, &QTimer::timeout, this, [this] {
            m_osdText.clear();
            update();
        });
    }
    m_osdTimer->start(qMax(300, ms));
    update();
}

void ReadingWindow::paintOsd(QPainter &p) const
{
    if (m_osdText.isEmpty() || m_cardRect.isEmpty())
        return;
    p.save();
    const QFont f = uiFont(12, true);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const qreal maxTextW = qMin<qreal>(qMax<qreal>(160.0, m_stageRect.width() - 96.0), 560.0);
    const QRectF bound = fm.boundingRect(QRectF(0, 0, maxTextW, 320),
                                         Qt::AlignCenter | Qt::TextWordWrap, m_osdText);
    const qreal w = qMin(maxTextW, bound.width()) + 36.0;
    const qreal h = bound.height() + 20.0;
    const QRectF pill(m_cardRect.center().x() - w / 2.0, m_cardRect.top() + 58.0, w, h);
    QPainterPath path;
    path.addRoundedRect(pill, h / 2.0, h / 2.0);
    QColor bg = Theme::ink();
    bg.setAlpha(238);
    p.fillPath(path, bg);
    QColor border = Theme::accent();
    border.setAlpha(110);
    p.setPen(QPen(border, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.setPen(Theme::paper());
    p.drawText(pill.adjusted(18, 10, -18, -10), Qt::AlignCenter | Qt::TextWordWrap, m_osdText);
    p.restore();
}

void ReadingWindow::paintError(QPainter &p, const Palette &pal)
{
    p.fillRect(m_stageRect, Theme::paper());
    p.setPen(pal.barText);
    p.setFont(uiFont(18, true));
    p.drawText(m_stageRect.adjusted(0, -20, 0, -20), Qt::AlignCenter, L10n::ui(QStringLiteral("打不开这本书")));
    p.setPen(pal.barMuted);
    p.setFont(uiFont(12));
    p.drawText(m_stageRect.adjusted(40, 30, -40, 30), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
               m_error.isEmpty() ? L10n::ui(QStringLiteral("没有可显示的内容")) : m_error);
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
            return L10n::ui(QStringLiteral("%1 / %2 · 卷轴")).arg(local + 1).arg(cnt);
        return QStringLiteral("%1 / %2").arg(local + 1).arg(cnt);
    }
    return L10n::ui(QStringLiteral("第 %1 / %2 章")).arg(m_chapter + 1).arg(m_novel.chapterCount());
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

void ReadingWindow::drawSlider(QPainter &p, const QRectF &rect, double ratio, const Palette &pal)
{
    p.save();
    const bool hovered = (m_hoverKind == HitKind::ProgressTrack);
    const bool active = hovered || m_draggingSlider;
    const qreal cy = rect.center().y();
    const qreal trackH = active ? 6.0 : 4.0;

    if (!m_isComic) {
        const QRectF track(rect.left(), cy - trackH / 2.0, rect.width(), trackH);
        QPainterPath tp;
        tp.addRoundedRect(track, trackH / 2.0, trackH / 2.0);
        p.fillPath(tp, pal.chromeTrack);
        // 小说在章边界画细竖线（章太多就不画，避免糊成一片）
        p.setPen(Qt::NoPen);
        const int cc = m_novel.chapterCount();
        if (cc > 1 && cc <= 80) {
            const QColor tick = pal.chromeMuted;
            for (int i = 1; i < cc; ++i) {
                const qreal tx = track.left() + track.width() * double(i) / double(cc);
                p.fillRect(QRectF(tx - 0.5, cy - 4.5, 1.0, 9.0), QColor(tick.red(), tick.green(), tick.blue(), 115));
            }
        }
        const double fillW = qMax(0.0, track.width() * qBound(0.0, ratio, 1.0));
        if (fillW > 0.5) {
            QPainterPath fp;
            fp.addRoundedRect(QRectF(track.left(), track.top(), fillW, track.height()), trackH / 2.0, trackH / 2.0);
            p.fillPath(fp, pal.chromeFill);
        }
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
        if (active && rect.width() > 1.0) {
            const double hoverRatio = m_draggingSlider ? qBound(0.0, ratio, 1.0) : progressHoverRatio();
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
        return;
    }

    // ---- 漫画：整本跨集的分段进度条（每集一段，段宽按该集页数占全书比例；段间留细缝）----
    const QVector<ComicProgressSegment> segs = comicProgressSegments();
    if (segs.isEmpty()) {
        p.restore();
        return;
    }
    const int pc = m_comic.pageCount();
    int curPage = qBound(0, m_pageIndex, pc - 1);
    if (m_comicMode == ComicMode::Scroll)
        curPage = qBound(0, currentScrollPage(), pc - 1);
    int curStart = curPage;
    int curLast = curPage;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(curPage);
        curStart = sp.first;
        curLast = sp.second >= 0 ? sp.second : sp.first;
    }
    const int curEp = m_comic.episodeOfPage(curStart);
    int curSeg = 0;
    for (int i = 0; i < segs.size(); ++i) {
        if (segs.at(i).episode == curEp) {
            curSeg = i;
            break;
        }
    }

    QVector<double> fills(segs.size(), 0.0);
    double knobX = segs.at(0).x;
    const double barLeft = segs.first().x;
    const double barRight = segs.last().x + segs.last().width;
    if (m_draggingSlider) {
        const double dragRatio = qBound(0.0, ratio, 1.0);
        const double x = barLeft + (barRight - barLeft) * dragRatio;
        const ComicProgressTarget tg = comicTargetFromSegments(segs, dragRatio);
        int hoverSeg = curSeg;
        for (int i = 0; i < segs.size(); ++i) {
            if (segs.at(i).episode == tg.episode) {
                hoverSeg = i;
                break;
            }
        }
        for (int i = 0; i < segs.size(); ++i) {
            if (i < hoverSeg)
                fills[i] = 1.0;
            else if (i == hoverSeg)
                fills[i] = qBound(0.0, (x - segs.at(i).x) / qMax(1.0, segs.at(i).width), 1.0);
        }
        knobX = qBound(barLeft, x, barRight);
    } else {
        const ComicProgressSegment &cs = segs.at(curSeg);
        const int localLast = qBound(0, qBound(curLast, cs.start, cs.start + cs.count - 1) - cs.start, cs.count - 1);
        const double fraction = qBound(0.0, double(localLast + 1) / double(qMax(1, cs.count)), 1.0);
        for (int i = 0; i < segs.size(); ++i) {
            if (i < curSeg)
                fills[i] = 1.0;
            else if (i == curSeg)
                fills[i] = fraction;
        }
        knobX = cs.x + cs.width * fraction;
    }

    // 悬停/拖动时高亮目标段
    int hoverSegHint = -1;
    if (active && !m_draggingSlider) {
        const double hr = progressHoverRatio();
        const ComicProgressTarget htg = comicTargetFromSegments(segs, hr);
        for (int i = 0; i < segs.size(); ++i) {
            if (segs.at(i).episode == htg.episode) {
                hoverSegHint = i;
                break;
            }
        }
    }

    p.setPen(Qt::NoPen);
    for (int i = 0; i < segs.size(); ++i) {
        const ComicProgressSegment &sg = segs.at(i);
        const QRectF tr(sg.x, cy - trackH / 2.0, sg.width, trackH);
        QPainterPath tp;
        tp.addRoundedRect(tr, trackH / 2.0, trackH / 2.0);
        p.fillPath(tp, pal.chromeTrack);
        if (hoverSegHint == i && i != curSeg) {
            p.fillPath(tp, QColor(pal.chromeFill.red(), pal.chromeFill.green(), pal.chromeFill.blue(), 40));
        }
        const double fw = sg.width * fills.at(i);
        if (fw > 0.5) {
            QPainterPath fp;
            fp.addRoundedRect(QRectF(sg.x, tr.top(), fw, trackH), trackH / 2.0, trackH / 2.0);
            p.fillPath(fp, pal.chromeFill);
        }
    }

    // 悬停但未拖动：在指针处画一个淡淡的落点提示（非填充）
    if (active && !m_draggingSlider && rect.width() > 1.0) {
        const double hx = qBound(barLeft, barLeft + (barRight - barLeft) * progressHoverRatio(), barRight);
        p.setBrush(QColor(pal.chromeFill.red(), pal.chromeFill.green(), pal.chromeFill.blue(), 165));
        p.drawEllipse(QPointF(hx, cy), 3.0, 3.0);
    }

    // 圆点：悬停 / 拖动时放大，外面加一圈淡淡的光晕
    const QPointF knob(knobX, cy);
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

    // 缩略图预览卡片（悬停停留后 / 拖动时立刻出现）
    if (active && rect.width() > 1.0) {
        const double hoverRatio = m_draggingSlider ? qBound(0.0, ratio, 1.0) : progressHoverRatio();
        if (m_draggingSlider || (m_thumbHoverActive && hovered))
            drawThumbPreview(p, rect, cy, hoverRatio, pal);
    }
    p.restore();
}

double ReadingWindow::progressHoverRatio() const
{
    if (m_progressRect.width() <= 1.0)
        return 0.0;
    return qBound(0.0, (m_mousePos.x() - m_progressRect.left()) / m_progressRect.width(), 1.0);
}

QVector<ReadingWindow::ComicProgressSegment> ReadingWindow::comicProgressSegments() const
{
    QVector<ComicProgressSegment> segs;
    if (!m_isComic)
        return segs;
    const int pc = m_comic.pageCount();
    if (pc <= 0 || m_progressRect.width() <= 1.0)
        return segs;
    struct RawSeg { int ep; int start; int count; };
    QVector<RawSeg> raw;
    const int epCount = m_comic.episodeCount();
    if (epCount > 1) {
        for (int e = 0; e < epCount; ++e) {
            const int st = m_comic.firstPageOfEpisode(e);
            const int rawCount = m_comic.episodePageCount(e);
            if (st < 0 || rawCount <= 0 || st >= pc)
                continue;
            const int cnt = qBound(0, rawCount, pc - st);
            if (cnt > 0)
                raw.append({e, st, cnt});
        }
    }
    if (raw.isEmpty())
        raw.append({-1, 0, pc});
    int totalPages = 0;
    for (const RawSeg &r : raw)
        totalPages += r.count;
    if (totalPages <= 0)
        return segs;
    const int n = raw.size();
    const double totalW = m_progressRect.width();
    double gap = 0.0;
    if (n > 1) {
        gap = (totalW / n >= 10.0) ? 3.0 : 1.5;
        if (gap * (n - 1) > totalW * 0.45)
            gap = 0.0;
    }
    const double usable = qMax(1.0, totalW - gap * (n - 1));
    double x = m_progressRect.left();
    const double rightEdge = m_progressRect.left() + totalW;
    for (int i = 0; i < n; ++i) {
        const double w = usable * double(raw.at(i).count) / double(totalPages);
        const double finalW = (i == n - 1) ? qMax(1.0, rightEdge - x) : qMax(1.0, w);
        segs.append({raw.at(i).ep, raw.at(i).start, raw.at(i).count, x, finalW});
        x += finalW + gap;
    }
    return segs;
}

ReadingWindow::ComicProgressTarget ReadingWindow::comicTargetFromSegments(
        const QVector<ComicProgressSegment> &segs, double ratio) const
{
    ComicProgressTarget t;
    if (segs.isEmpty())
        return t;
    ratio = qBound(0.0, ratio, 1.0);
    const double barLeft = segs.first().x;
    const double barRight = segs.last().x + segs.last().width;
    const double x = barLeft + (barRight - barLeft) * ratio;
    int best = 0;
    double bestDist = 1e9;
    for (int i = 0; i < segs.size(); ++i) {
        const double l = segs.at(i).x;
        const double r = l + segs.at(i).width;
        if (x >= l && x <= r) {
            best = i;
            bestDist = 0.0;
            break;
        }
        const double d = x < l ? l - x : x - r;
        if (d < bestDist) {
            bestDist = d;
            best = i;
        }
    }
    const ComicProgressSegment &sg = segs.at(best);
    const double tnorm = qBound(0.0, (x - sg.x) / qMax(1.0, sg.width), 1.0);
    t.episode = sg.episode;
    t.start = sg.start;
    t.count = sg.count;
    t.local = qBound(0, int(std::floor(tnorm * sg.count)), sg.count - 1);
    if (m_comicMode == ComicMode::Double) {
        const auto sp = ReaderMath::spreadForPage(t.local, t.count, true);
        t.pages.append(t.start + sp.first);
        if (sp.second >= 0)
            t.pages.append(t.start + sp.second);
    } else {
        t.pages.append(t.start + t.local);
    }
    return t;
}

ReadingWindow::ComicProgressTarget ReadingWindow::comicProgressTarget(double ratio) const
{
    if (!m_isComic)
        return ComicProgressTarget();
    const QVector<ComicProgressSegment> segs = comicProgressSegments();
    return comicTargetFromSegments(segs, ratio);
}

double ReadingWindow::comicProgressBarRatioForCurrent() const
{
    if (!m_isComic || m_progressRect.width() <= 1.0)
        return 0.0;
    const QVector<ComicProgressSegment> segs = comicProgressSegments();
    const int pc = m_comic.pageCount();
    if (segs.isEmpty() || pc <= 0)
        return 0.0;
    const int curPg = qBound(0, m_pageIndex, pc - 1);
    const int ep = m_comic.episodeOfPage(curPg);
    int segIdx = 0;
    for (int i = 0; i < segs.size(); ++i) {
        if (segs.at(i).episode == ep) {
            segIdx = i;
            break;
        }
    }
    const ComicProgressSegment &sg = segs.at(segIdx);
    int last = curPg;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(curPg);
        last = sp.second >= 0 ? sp.second : sp.first;
    }
    const int localLast = qBound(0, qBound(last, sg.start, sg.start + sg.count - 1) - sg.start, sg.count - 1);
    const double fraction = qBound(0.0, double(localLast + 1) / double(qMax(1, sg.count)), 1.0);
    const double x = sg.x + sg.width * fraction;
    return qBound(0.0, (x - m_progressRect.left()) / qMax(1.0, m_progressRect.width()), 1.0);
}

QString ReadingWindow::pageLabelForSpread(int start) const
{
    if (!m_isComic || m_comic.pageCount() <= 0)
        return QString();
    const int pc = m_comic.pageCount();
    start = qBound(0, start, pc - 1);
    const int ep = m_comic.episodeOfPage(start);
    const int epStart = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
    const QVector<int> pages = spreadPages(start);
    const QString prefix = m_comic.episodeCount() > 1 && ep >= 0
            ? L10n::ui(QStringLiteral("第 %1 集 · ")).arg(ep + 1) : QString();
    const int firstLocal = pages.value(0, start) - epStart + 1;
    if (pages.size() == 2) {
        const int secondLocal = pages.at(1) - epStart + 1;
        return prefix + L10n::ui(QStringLiteral("第 %1–%2 页")).arg(firstLocal).arg(secondLocal);
    }
    return prefix + L10n::ui(QStringLiteral("第 %1 页")).arg(firstLocal);
}

QString ReadingWindow::progressBubbleText(double ratio) const
{
    ratio = qBound(0.0, ratio, 1.0);
    if (m_isComic) {
        const ComicProgressTarget tg = comicProgressTarget(ratio);
        if (tg.pages.isEmpty())
            return QString();
        const int pc = m_comic.pageCount();
        const int globalPage = qBound(0, tg.pages.first(), qMax(0, pc - 1));
        const int pct = qRound(ReaderMath::comicPercent(globalPage, pc));
        const QString prefix = m_comic.episodeCount() > 1 && tg.episode >= 0
                ? L10n::ui(QStringLiteral("第 %1 集 · ")).arg(tg.episode + 1) : QString();
        if (m_comicMode == ComicMode::Double) {
            const auto sp = ReaderMath::spreadForPage(tg.local, tg.count, true);
            if (sp.second >= 0)
                return prefix + L10n::ui(QStringLiteral("第 %1–%2 页 · %3%")).arg(sp.first + 1).arg(sp.second + 1).arg(pct);
        }
        return prefix + L10n::ui(QStringLiteral("第 %1 页 · %2%")).arg(tg.local + 1).arg(pct);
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

void ReadingWindow::drawThumbPreview(QPainter &p, const QRectF &track, qreal cy, double hoverRatio,
                                     const Palette &pal)
{
    if (!m_isComic || track.width() <= 1.0)
        return;
    const ComicProgressTarget tg = comicProgressTarget(hoverRatio);
    if (tg.pages.isEmpty())
        return;
    const int key = tg.pages.first();
    auto cacheIt = m_thumbCache.find(key);
    if (cacheIt != m_thumbCache.end())
        applyThumbTone(cacheIt.value());
    const bool failed = (cacheIt == m_thumbCache.end()) && m_thumbFailedKeys.contains(key);
    const bool loading = (cacheIt == m_thumbCache.end()) && !failed;

    QSizeF imgSize;
    if (cacheIt != m_thumbCache.end() && !cacheIt.value().logicalSize.isEmpty()) {
        imgSize = cacheIt.value().logicalSize;
    } else {
        // 还没拿到缩略图时，用已经缓存的页面宽高估算占位框比例，避免卡片忽大忽小
        double aspect = 3.0 / 4.0;
        if (tg.pages.size() == 2) {
            double w = 0.0, h = 0.0;
            for (int pg : tg.pages) {
                const QSize sz = m_pageSizes.value(pg, QSize(3, 4));
                w += qMax(1, sz.width());
                h = qMax(h, double(qMax(1, sz.height())));
            }
            aspect = w / qMax(1.0, h);
        } else {
            const QSize sz = m_pageSizes.value(tg.pages.first(), QSize(3, 4));
            aspect = double(qMax(1, sz.width())) / double(qMax(1, sz.height()));
        }
        imgSize = QSizeF(kPreviewMaxH * aspect, kPreviewMaxH);
        if (imgSize.width() > kPreviewMaxW) {
            const double s = kPreviewMaxW / imgSize.width();
            imgSize *= s;
        }
        if (imgSize.height() > kPreviewMaxH) {
            const double s = kPreviewMaxH / imgSize.height();
            imgSize *= s;
        }
    }

    const QString tip = progressBubbleText(hoverRatio);
    const QFont f = uiFont(11, true);
    const QFontMetricsF fm(f);
    const qreal pad = 6.0;
    const qreal labelH = 22.0;
    const qreal imgGap = 5.0;
    const qreal labelW = qMin<qreal>(kPreviewMaxW, fm.horizontalAdvance(tip));
    const qreal cardW = qMax<qreal>(90.0, qMax(imgSize.width(), labelW) + pad * 2.0);
    const qreal cardH = imgSize.height() + imgGap + labelH + pad * 2.0;
    qreal bx = track.left() + track.width() * hoverRatio - cardW / 2.0;
    bx = qBound(m_cardRect.left() + 8.0, bx, m_cardRect.right() - 8.0 - cardW);
    const qreal bottom = cy - 16.0;
    QRectF card(bx, bottom - cardH, cardW, cardH);
    if (card.top() < m_cardRect.top() + 8.0)
        card.moveTop(m_cardRect.top() + 8.0);

    const QColor cardBg(0x20, 0x1d, 0x1a, 247);
    QPainterPath cp;
    cp.addRoundedRect(card, 10.0, 10.0);
    p.fillPath(cp.translated(0.0, 2.0), QColor(0, 0, 0, 72));
    p.fillPath(cp, cardBg);
    p.setPen(QPen(QColor(255, 255, 255, 34), 1.0));
    p.drawPath(cp);

    const qreal tipX = qBound(card.left() + 14.0, track.left() + track.width() * hoverRatio, card.right() - 14.0);
    QPainterPath tri;
    tri.moveTo(tipX - 5.5, card.bottom() - 0.5);
    tri.lineTo(tipX + 5.5, card.bottom() - 0.5);
    tri.lineTo(tipX, card.bottom() + 5.0);
    tri.closeSubpath();
    p.fillPath(tri, cardBg);

    const QRectF imgRect(card.left() + pad + (card.width() - pad * 2.0 - imgSize.width()) / 2.0,
                         card.top() + pad, imgSize.width(), imgSize.height());
    QPainterPath ip;
    ip.addRoundedRect(imgRect, 6.0, 6.0);
    p.save();
    p.setClipPath(ip);
    if (cacheIt != m_thumbCache.end() && !cacheIt.value().pix.isNull()) {
        p.drawPixmap(imgRect.topLeft(), cacheIt.value().pix);
    } else {
        p.fillRect(imgRect, QColor(255, 255, 255, 16));
        p.setFont(uiFont(11));
        p.setPen(pal.chromeMuted);
        p.drawText(imgRect, Qt::AlignCenter, failed ? L10n::ui(QStringLiteral("无法预览"))
                                                    : L10n::ui(QStringLiteral("载入中…")));
    }
    p.restore();

    const QRectF labelRect(card.left() + pad, imgRect.bottom() + imgGap, card.width() - pad * 2.0, labelH);
    p.setFont(f);
    p.setPen(QColor(0xf2, 0xee, 0xe5, 242));
    p.drawText(labelRect, Qt::AlignCenter, fm.elidedText(tip, Qt::ElideRight, labelRect.width()));
}

void ReadingWindow::paintChrome(QPainter &p, const Palette &pal)
{
    if (!m_ready || m_tocOpen || !m_chromeVisible || m_slackMode)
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
        gb.setColorAt(0.0, QColor(14, 12, 10, 232));
        gb.setColorAt(0.55, QColor(14, 12, 10, 190));
        gb.setColorAt(0.82, QColor(14, 12, 10, 110));
        gb.setColorAt(1.0, QColor(14, 12, 10, 0));
        p.fillRect(m_bottomBarRect, gb);
    }

    // ---- 顶条：书名（右侧给时间 / 电量与三个窗口按钮留位置）----
    const QFont titleFont = uiFont(13, true);
    const QRectF titleRect(m_cardRect.left() + 22.0, m_topBarRect.top(),
                           qMax(40.0, m_cardRect.width() - 22.0 - 10.0 - 3 * 36.0 - 12.0 - 136.0), 46.0);
    p.setFont(titleFont);
    p.setPen(QColor(pal.chromeFg.red(), pal.chromeFg.green(), pal.chromeFg.blue(), 235));
    p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetricsF(titleFont).elidedText(m_book.title, Qt::ElideRight, titleRect.width()));
    paintClockBattery(p, pal);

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
            sub = L10n::ui(QStringLiteral("双页"));
        } else if (m_comicMode == ComicMode::Scroll) {
            curNum = QStringLiteral("%1").arg(local + 1);
            totalStr = QStringLiteral(" / %1").arg(epCount);
            sub = L10n::ui(QStringLiteral("卷轴"));
        } else {
            curNum = QStringLiteral("%1").arg(local + 1);
            totalStr = QStringLiteral(" / %1").arg(epCount);
            sub = L10n::ui(QStringLiteral("单页"));
        }
        const QString subBase = sub;
        if (m_comic.episodeCount() > 1 && ep >= 0)
            sub += L10n::ui(QStringLiteral(" · 第 %1 集 %2")).arg(ep + 1).arg(m_comic.episodeTitle(ep));
        if (qAbs(m_zoom - 1.0) > 0.001)
            sub += QStringLiteral(" · %1%").arg(qRound(m_zoom * 100.0));
        // 广告页标记优先放在行首，避免被长集名省略号吞掉
        if (currentSpreadIsAd())
            sub = L10n::ui(QStringLiteral("广告页 · ")) + subBase;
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
                   L10n::ui(QStringLiteral("第 %1 / %2 章")).arg(m_chapter + 1).arg(m_novel.chapterCount()));
        const QString title = m_novel.chapterTitle(m_chapter);
        p.setFont(uiFont(11));
        p.setPen(pal.chromeMuted);
        p.drawText(line2, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(uiFont(11)).elidedText(title, Qt::ElideRight, infoW));
    }

    // ---- 进度条（拖动时显示目标位置，松手才真正跳转）----
    drawSlider(p, m_progressRect, m_draggingSlider ? m_sliderDragRatio : progressRatio(), pal);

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
        case HitKind::EpisodeMenu: {
            const int ep = qBound(0, m_comic.episodeOfPage(m_pageIndex), qMax(0, m_comic.episodeCount() - 1));
            const QString label = m_comic.episodeCount() > 1
                    ? L10n::ui(QStringLiteral("第 %1 / %2 集 ▾")).arg(ep + 1).arg(m_comic.episodeCount())
                    : L10n::ui(QStringLiteral("选集 ▾"));
            drawSegChip(p, h.rect, label, m_episodeMenuOpen, hover, pressed, true, pal);
            break;
        }
        case HitKind::SlackMode:
            drawSegChip(p, h.rect, L10n::ui(QStringLiteral("摸鱼")), false, hover, pressed, true, pal);
            break;
        default:
            break;
        }
    }

    // ---- 设置面板 / 选集弹层 ----
    if (m_settingsOpen)
        paintPanel(p, pal);
    if (m_episodeMenuOpen)
        paintEpisodeMenu(p, pal);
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
            ? QStringList{L10n::ui(QStringLiteral("阅读模式")), L10n::ui(QStringLiteral("缩放")), L10n::ui(QStringLiteral("页间距")),
                          L10n::ui(QStringLiteral("自动翻页")), L10n::ui(QStringLiteral("亮度")), L10n::ui(QStringLiteral("对比度")),
                          L10n::ui(QStringLiteral("底色")), L10n::ui(QStringLiteral("广告页"))}
            : QStringList{L10n::ui(QStringLiteral("字号")), L10n::ui(QStringLiteral("行距")), L10n::ui(QStringLiteral("主题")),
                          L10n::ui(QStringLiteral("自动翻页")), L10n::ui(QStringLiteral("亮度")), L10n::ui(QStringLiteral("对比度"))};
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    for (int i = 0; i < labels.size(); ++i) {
        const QRectF lr(m_panelRect.left() + 16.0, m_panelRect.top() + 16.0 + i * 42.0, 52.0, 30.0);
        p.drawText(lr, Qt::AlignVCenter | Qt::AlignLeft, labels.at(i));
    }

    // 控件（矩形已经在 rebuildHits 里算好，这里只画）
    for (const Hit &h : m_hits) {
        const bool hover = (m_hoverKind == h.kind && m_hoverArg == h.arg);
        const bool pressed = (m_pressedKind == h.kind && m_pressedArg == h.arg);
        switch (h.kind) {
        case HitKind::ModeSingle:
            drawSegChip(p, h.rect, L10n::ui(QStringLiteral("单页")), m_comicMode == ComicMode::Single, hover, pressed, true, pal);
            break;
        case HitKind::ModeDouble:
            drawSegChip(p, h.rect, L10n::ui(QStringLiteral("双页")), m_comicMode == ComicMode::Double, hover, pressed, true, pal);
            break;
        case HitKind::ModeScroll:
            drawSegChip(p, h.rect, L10n::ui(QStringLiteral("卷轴")), m_comicMode == ComicMode::Scroll, hover, pressed, true, pal);
            break;
        case HitKind::Slider: {
            const SettingSlider id = static_cast<SettingSlider>(h.arg);
            const bool active = m_settingSliderDragging && m_activeSettingSlider == h.arg;
            drawSettingSlider(p, h.rect, settingSliderRatio(id), hover, active,
                              settingSliderValueText(id), pal);
            break;
        }
        case HitKind::AutoTurn: {
            const int sec = qBound(0, h.arg, 10);
            const QString label = sec == 0 ? L10n::ui(QStringLiteral("关")) : QStringLiteral("%1s").arg(sec);
            drawSegChip(p, h.rect, label, m_autoTurnSec == sec, hover, pressed, true, pal);
            break;
        }
        case HitKind::BgColor: {
            const int idx = qBound(0, h.arg, 3);
            const QColor c(kStageBgPresets[idx]);
            drawThemeChip(p, h.rect, L10n::ui(QString::fromUtf8(kStageBgNames[idx])), c,
                          m_stageBgColor.name() == c.name(), hover, pressed, pal);
            break;
        }
        case HitKind::MarkAd:
            drawSegChip(p, h.rect, currentSpreadIsAd() ? L10n::ui(QStringLiteral("取消广告标记")) : L10n::ui(QStringLiteral("标记当前页为广告")),
                        currentSpreadIsAd(), hover, pressed, true, pal);
            break;
        case HitKind::ThemePaper:
            drawThemeChip(p, h.rect, L10n::ui(QStringLiteral("纸白")), QColor(0xf4, 0xf0, 0xe6),
                          m_novelTheme == NovelTheme::Paper, hover, pressed, pal);
            break;
        case HitKind::ThemeSepia:
            drawThemeChip(p, h.rect, L10n::ui(QStringLiteral("暖黄")), QColor(0xf0, 0xe2, 0xc4),
                          m_novelTheme == NovelTheme::Sepia, hover, pressed, pal);
            break;
        case HitKind::ThemeNight:
            drawThemeChip(p, h.rect, L10n::ui(QStringLiteral("墨黑")), QColor(0x1e, 0x1c, 0x19),
                          m_novelTheme == NovelTheme::Night, hover, pressed, pal);
            break;
        default:
            break;
        }
    }
    p.restore();
}

void ReadingWindow::drawSettingSlider(QPainter &p, const QRectF &rect, double ratio, bool hover, bool pressed,
                                      const QString &valueText, const Palette &pal) const
{
    p.save();
    if (hover || pressed) {
        const QRectF glowRect(rect.left() - 2.0, rect.top() + 2.0, rect.width() + 4.0, rect.height() - 4.0);
        QPainterPath gp;
        gp.addRoundedRect(glowRect, 8.0, 8.0);
        p.fillPath(gp, pal.barHover);
    }
    const bool solid = pal.chromeSolid;
    const QColor trackCol = solid ? pal.track : QColor(255, 255, 255, 40);
    const QColor fillCol = solid ? pal.trackFill : QColor(0xf2, 0xee, 0xe3);
    const qreal cy = rect.center().y();
    const qreal trackLeft = rect.left() + 8.0;
    const qreal trackW = qMax(1.0, rect.width() - 16.0);
    const qreal t = qBound(0.0, ratio, 1.0);
    const QRectF track(trackLeft, cy - 2.0, trackW, 4.0);
    QPainterPath tp;
    tp.addRoundedRect(track, 2.0, 2.0);
    p.fillPath(tp, trackCol);
    const qreal fillW = trackW * t;
    if (fillW > 0.5) {
        QPainterPath fp;
        fp.addRoundedRect(QRectF(trackLeft, cy - 2.0, fillW, 4.0), 2.0, 2.0);
        p.fillPath(fp, fillCol);
    }
    const QPointF knob(trackLeft + fillW, cy);
    p.setPen(Qt::NoPen);
    if (hover || pressed) {
        p.setBrush(QColor(fillCol.red(), fillCol.green(), fillCol.blue(), solid ? 36 : 42));
        p.drawEllipse(knob, 11.5, 11.5);
    }
    p.setBrush(fillCol);
    p.drawEllipse(knob, pressed ? 6.5 : (hover ? 6.0 : 5.5), pressed ? 6.5 : (hover ? 6.0 : 5.5));
    if (solid) {
        p.setPen(QPen(QColor(255, 255, 255, 190), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(knob, pressed ? 4.8 : 4.0, pressed ? 4.8 : 4.0);
    }
    const QRectF valueRect(rect.right() + 6.0, rect.top(), 48.0, rect.height());
    p.setFont(uiFont(12, true));
    p.setPen(pal.barText);
    p.drawText(valueRect, Qt::AlignVCenter | Qt::AlignRight, valueText);
    p.restore();
}

double ReadingWindow::settingSliderRatio(SettingSlider id) const
{
    double r = 0.0;
    switch (id) {
    case SettingSlider::Zoom:
        r = (m_zoom - kMinZoom) / (kMaxZoom - kMinZoom);
        break;
    case SettingSlider::PageGap:
        r = double(m_pageGap - AppSettings::kMinComicPageGap)
                / double(qMax(1, AppSettings::kMaxComicPageGap - AppSettings::kMinComicPageGap));
        break;
    case SettingSlider::Brightness:
        r = double(m_readingBrightness - AppSettings::kMinReadingBrightness)
                / double(qMax(1, AppSettings::kMaxReadingBrightness - AppSettings::kMinReadingBrightness));
        break;
    case SettingSlider::Contrast:
        r = double(m_readingContrast - AppSettings::kMinReadingContrast)
                / double(qMax(1, AppSettings::kMaxReadingContrast - AppSettings::kMinReadingContrast));
        break;
    case SettingSlider::FontSize:
        r = double(m_novelFontPx - AppSettings::kMinNovelFontSize)
                / double(qMax(1, AppSettings::kMaxNovelFontSize - AppSettings::kMinNovelFontSize));
        break;
    case SettingSlider::LineHeight:
        r = (m_novelLineHeight - AppSettings::kMinLineHeight)
                / qMax(0.001, AppSettings::kMaxLineHeight - AppSettings::kMinLineHeight);
        break;
    }
    return qBound(0.0, r, 1.0);
}

QString ReadingWindow::settingSliderValueText(SettingSlider id) const
{
    switch (id) {
    case SettingSlider::Zoom:
        return QStringLiteral("%1%").arg(qRound(m_zoom * 100.0));
    case SettingSlider::PageGap:
        return m_pageGap <= 0 ? L10n::ui(QStringLiteral("无")) : QStringLiteral("%1px").arg(m_pageGap);
    case SettingSlider::Brightness:
        return QStringLiteral("%1%").arg(m_readingBrightness);
    case SettingSlider::Contrast:
        return QStringLiteral("%1%").arg(m_readingContrast);
    case SettingSlider::FontSize:
        return QStringLiteral("%1").arg(m_novelFontPx);
    case SettingSlider::LineHeight:
        return QString::number(m_novelLineHeight, 'f', 2);
    }
    return QString();
}

void ReadingWindow::paintEpisodeMenu(QPainter &p, const Palette &pal)
{
    if (!m_episodeMenuOpen || m_episodeRect.isEmpty())
        return;
    p.save();
    QPainterPath path;
    path.addRoundedRect(m_episodeRect.adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    p.fillPath(path, pal.panelBg);
    p.setPen(QPen(pal.panelBorder, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);

    // 标题行：选集 + 共 N 集
    p.setFont(uiFont(13, true));
    p.setPen(pal.barText);
    p.drawText(QRectF(m_episodeRect.left() + 16.0, m_episodeRect.top(), 120.0, kEpisodeHeaderH),
               Qt::AlignVCenter | Qt::AlignLeft, L10n::ui(QStringLiteral("选集")));
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    p.drawText(QRectF(m_episodeRect.left(), m_episodeRect.top(), m_episodeRect.width() - 16.0, kEpisodeHeaderH),
               Qt::AlignVCenter | Qt::AlignRight, L10n::ui(QStringLiteral("共 %1 集")).arg(m_comic.episodeCount()));
    p.fillRect(QRectF(m_episodeRect.left(), m_episodeRect.top() + kEpisodeHeaderH - 1.0,
                      m_episodeRect.width(), 1.0), pal.panelBorder);

    const QRectF list = episodeListRect();
    p.save();
    p.setClipRect(list);
    const int curEp = m_comic.episodeOfPage(m_pageIndex);
    const QFont titleFont = uiFont(13);
    const QFont curTitleFont = uiFont(13, true);
    const QFont smallFont = uiFont(11);
    const QFontMetricsF titleFm(titleFont);
    const QFontMetricsF smallFm(smallFont);
    const int n = m_comic.episodeCount();
    const int firstRow = qMax(0, int((m_episodeScroll - 6) / kEpisodeRowH));
    for (int i = firstRow; i < n; ++i) {
        const double y = list.top() + 6.0 + i * kEpisodeRowH - m_episodeScroll;
        if (y > list.bottom())
            break;
        const QRectF row(m_episodeRect.left() + 10.0, y, m_episodeRect.width() - 20.0, kEpisodeRowH - 6.0);
        const bool cur = (i == curEp);
        const bool hov = (m_hoverKind == HitKind::EpisodeRow && m_hoverArg == i);
        if (cur) {
            QPainterPath rp;
            rp.addRoundedRect(row, 8, 8);
            p.fillPath(rp, pal.accentSoft);
        } else if (hov) {
            QPainterPath rp;
            rp.addRoundedRect(row, 8, 8);
            p.fillPath(rp, pal.barHover);
        }
        if (cur) {
            QPainterPath bar;
            bar.addRoundedRect(QRectF(row.left(), row.top() + 8.0, 2.5, row.height() - 16.0), 1.25, 1.25);
            p.fillPath(bar, pal.accent);
        }
        // 左侧：第 N 集
        const QString epNum = L10n::ui(QStringLiteral("第 %1 集")).arg(i + 1);
        p.setFont(cur ? curTitleFont : titleFont);
        p.setPen(cur ? pal.accentText : pal.barText);
        p.drawText(QRectF(row.left() + 14.0, row.top(), 58.0, row.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, epNum);
        // 右侧：页数
        const QString pageText = L10n::ui(QStringLiteral("%1 页")).arg(m_comic.episodePageCount(i));
        p.setFont(smallFont);
        p.setPen(cur ? pal.accentText : pal.barMuted);
        const double pageW = smallFm.horizontalAdvance(pageText);
        p.drawText(QRectF(row.right() - pageW - 12.0, row.top(), pageW + 12.0, row.height()),
                   Qt::AlignVCenter | Qt::AlignRight, pageText);
        // 中间：集名
        const double titleLeft = row.left() + 76.0;
        const double titleRight = row.right() - pageW - 20.0;
        const double titleW = qMax(10.0, titleRight - titleLeft);
        const QString epTitle = m_comic.episodeTitle(i);
        p.setFont(cur ? curTitleFont : titleFont);
        p.setPen(cur ? pal.accentText : pal.barText);
        p.drawText(QRectF(titleLeft, row.top(), titleW, row.height()),
                   Qt::AlignVCenter | Qt::AlignLeft,
                   (cur ? QFontMetricsF(curTitleFont) : titleFm).elidedText(epTitle, Qt::ElideRight, titleW));
    }
    p.restore();

    const int maxS = episodeMaxScroll();
    if (maxS > 0) {
        const double listH = list.height();
        const double total = listH + maxS;
        const double thumbH = qMax(26.0, listH * listH / total);
        const double thumbY = list.top() + (listH - thumbH) * (double(m_episodeScroll) / double(maxS));
        QPainterPath sp;
        sp.addRoundedRect(QRectF(m_episodeRect.right() - 9.0, thumbY, 3.0, thumbH), 1.5, 1.5);
        p.fillPath(sp, QColor(pal.barMuted.red(), pal.barMuted.green(), pal.barMuted.blue(), 110));
    }
    p.restore();
}

void ReadingWindow::paintJumpOverlay(QPainter &p, const Palette &pal)
{
    if (!m_jumpOpen)
        return;
    p.save();
    p.fillRect(m_cardRect, QColor(14, 12, 10, 128));
    const QSizeF ps(qMin(340.0, m_cardRect.width() - 40.0), 168.0);
    const QRectF panel(m_cardRect.center().x() - ps.width() / 2.0,
                       m_cardRect.center().y() - ps.height() / 2.0, ps.width(), ps.height());
    QPainterPath path;
    path.addRoundedRect(panel, 14, 14);
    p.fillPath(path, pal.panelBg);
    p.setPen(QPen(pal.panelBorder, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);

    const int pc = m_comic.pageCount();
    const int cur = qBound(0, m_pageIndex, qMax(0, pc - 1));
    const int ep = m_comic.episodeOfPage(cur);
    const int epCount = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);

    p.setFont(uiFont(14, true));
    p.setPen(pal.barText);
    p.drawText(QRectF(panel.left(), panel.top() + 16.0, panel.width(), 24.0), Qt::AlignCenter,
               L10n::ui(QStringLiteral("跳到第几页")));
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    const QString sub = m_comic.episodeCount() > 1 && ep >= 0
            ? L10n::ui(QStringLiteral("当前第 %1 集 · 共 %2 页")).arg(ep + 1).arg(epCount)
            : L10n::ui(QStringLiteral("共 %1 页")).arg(epCount);
    p.drawText(QRectF(panel.left(), panel.top() + 42.0, panel.width(), 20.0), Qt::AlignCenter, sub);

    const QRectF inputRect(panel.center().x() - 96.0, panel.top() + 72.0, 192.0, 40.0);
    QPainterPath ip;
    ip.addRoundedRect(inputRect, 9, 9);
    p.fillPath(ip, pal.barHover);
    p.setPen(QPen(pal.accentSoftLine, 1.2));
    p.drawPath(ip);
    if (m_jumpBuffer.isEmpty()) {
        p.setFont(uiFont(13));
        p.setPen(pal.barMuted);
        p.drawText(inputRect.adjusted(12.0, 0.0, -12.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft,
                   L10n::ui(QStringLiteral("输入页码")));
    } else {
        p.setFont(uiFont(16, true));
        p.setPen(pal.barText);
        p.drawText(inputRect.adjusted(12.0, 0.0, -12.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft,
                   m_jumpBuffer + QStringLiteral("▏"));
    }
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    p.drawText(QRectF(panel.left(), panel.top() + 122.0, panel.width(), 20.0), Qt::AlignCenter,
               L10n::ui(QStringLiteral("Enter 跳转 · Esc 取消")));
    p.restore();
}

void ReadingWindow::paintClockBattery(QPainter &p, const Palette &pal)
{
    int pct = -1;
    bool charging = false;
#ifdef Q_OS_WIN
    SYSTEM_POWER_STATUS sps;
    if (GetSystemPowerStatus(&sps)) {
        if (sps.BatteryLifePercent <= 100)
            pct = sps.BatteryLifePercent;
        charging = (sps.ACLineStatus == 1) || ((sps.BatteryFlag & 8) != 0);
    }
#endif
    const qreal areaRight = m_cardRect.right() - 10.0 - 3.0 * 36.0 - 12.0;
    const QRectF area(areaRight - 136.0, m_topBarRect.top(), 136.0, 46.0);
    const QString timeStr = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    const QFont timeFont = uiFont(12, true);
    p.setFont(timeFont);
    p.setPen(QColor(pal.chromeFg.red(), pal.chromeFg.green(), pal.chromeFg.blue(), 225));
    if (pct < 0) {
        p.drawText(area, Qt::AlignVCenter | Qt::AlignRight, timeStr);
        return;
    }
    const QString pctStr = QStringLiteral("%1%").arg(pct);
    const QFont pctFont = uiFont(11);
    const qreal pctW = QFontMetricsF(pctFont).horizontalAdvance(pctStr);
    const qreal timeW = QFontMetricsF(timeFont).horizontalAdvance(timeStr);
    const qreal contentW = timeW + 14.0 + 24.0 + 5.0 + pctW;
    qreal x = area.right() - contentW;
    const qreal cy = area.center().y();
    p.drawText(QRectF(x, area.top(), timeW + 2.0, area.height()), Qt::AlignVCenter | Qt::AlignLeft, timeStr);
    x += timeW + 14.0;
    // 小电池图标：外框 + 正极凸起 + 按百分比填充
    const QRectF body(x, cy - 5.5, 21.0, 11.0);
    const QColor fg(pal.chromeFg.red(), pal.chromeFg.green(), pal.chromeFg.blue(), 220);
    QColor fill = charging ? QColor(0xd9, 0xa3, 0x72) : fg;
    if (!charging && pct <= 20)
        fill = QColor(0xd8, 0x7a, 0x5e);
    p.setPen(QPen(fg, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(body, 2.5, 2.5);
    p.fillRect(QRectF(body.right() + 0.8, cy - 2.8, 2.0, 5.6), fg);
    const qreal innerMax = body.width() - 4.0;
    const qreal innerW = qMax(1.5, innerMax * qBound(0, pct, 100) / 100.0);
    p.fillRect(QRectF(body.left() + 2.0, body.top() + 2.0, innerW, body.height() - 4.0), fill);
    x += 24.0 + 5.0;
    p.setFont(pctFont);
    p.setPen(QColor(pal.chromeMuted.red(), pal.chromeMuted.green(), pal.chromeMuted.blue(), 230));
    p.drawText(QRectF(x, area.top(), pctW + 4.0, area.height()), Qt::AlignVCenter | Qt::AlignLeft, pctStr);
}

void ReadingWindow::paintSlackCover(QPainter &p)
{
    // 摸鱼模式：用一页“正在写的 Word 文档”把阅读画面遮住（Esc 或 ` 返回阅读）
    const QRectF r = m_cardRect;
    p.save();
    p.setClipRect(r);
    p.fillRect(r, QColor(0xee, 0xf1, 0xf5));

    // 顶部标题栏
    const QRectF top(r.left(), r.top(), r.width(), 30.0);
    p.fillRect(top, QColor(0x2b, 0x57, 0x9a));
    p.setFont(uiFont(11, true));
    p.setPen(QColor(0xff, 0xff, 0xff, 235));
    p.drawText(QRectF(top.left() + 16.0, top.top(), top.width() * 0.6, top.height()),
               Qt::AlignVCenter | Qt::AlignLeft, L10n::ui(QStringLiteral("季度工作总结.docx - Word")));
    QFont mf(QStringLiteral("Segoe MDL2 Assets"));
    mf.setPixelSize(11);
    p.setFont(mf);
    p.setPen(QColor(255, 255, 255, 200));
    p.drawText(QRectF(top.right() - 96.0, top.top(), 86.0, top.height()), Qt::AlignVCenter | Qt::AlignRight,
               QStringLiteral("\uE921   \uE922   \uE8BB"));

    // 上方功能区
    const QRectF ribbon(r.left(), top.bottom(), r.width(), 58.0);
    p.fillRect(ribbon, QColor(0xf8, 0xf9, 0xfb));
    p.fillRect(QRectF(ribbon.left(), ribbon.bottom() - 1.0, ribbon.width(), 1.0), QColor(0xdc, 0xe1, 0xe7));
    const QStringList tabs = {L10n::ui(QStringLiteral("文件")), L10n::ui(QStringLiteral("开始")), L10n::ui(QStringLiteral("插入")),
                              L10n::ui(QStringLiteral("布局")), L10n::ui(QStringLiteral("引用")), L10n::ui(QStringLiteral("审阅")), L10n::ui(QStringLiteral("视图"))};
    const QFont tabFont = uiFont(11);
    p.setFont(tabFont);
    const QFontMetricsF tfm(tabFont);
    qreal tx = ribbon.left() + 22.0;
    for (int i = 0; i < tabs.size(); ++i) {
        const qreal tw = tfm.horizontalAdvance(tabs.at(i));
        const bool active = (i == 1);
        p.setPen(active ? QColor(0x2b, 0x57, 0x9a) : QColor(0x5b, 0x64, 0x6e));
        p.drawText(QRectF(tx, ribbon.top(), tw + 2.0, ribbon.height()), Qt::AlignVCenter | Qt::AlignLeft, tabs.at(i));
        if (active)
            p.fillRect(QRectF(tx, ribbon.bottom() - 4.0, tw, 2.0), QColor(0x2b, 0x57, 0x9a));
        tx += tw + 18.0;
    }
    // 伪工具栏占位小条
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 9; ++i) {
        const QRectF b(ribbon.left() + 22.0 + i * 44.0, ribbon.top() + 34.0, 30.0, 10.0);
        p.setBrush(QColor(0xc9, 0xd0, 0xd8));
        p.drawRoundedRect(b, 3.0, 3.0);
    }

    // 纸张
    const qreal pageW = qMin<qreal>(720.0, r.width() - 120.0);
    const QRectF page(r.center().x() - pageW / 2.0, ribbon.bottom() + 26.0, pageW, r.height() - ribbon.height() - 76.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 18));
    p.drawRoundedRect(page.translated(0.0, 2.0), 2.0, 2.0);
    p.setBrush(QColor(0xff, 0xff, 0xff));
    p.drawRoundedRect(page, 2.0, 2.0);

    const qreal padX = qMin<qreal>(64.0, pageW * 0.1);
    qreal y = page.top() + 38.0;
    const qreal textW = page.width() - 2.0 * padX;
    p.setFont(uiFont(20, true));
    p.setPen(QColor(0x22, 0x26, 0x2b));
    p.drawText(QRectF(page.left() + padX, y, textW, 30.0), Qt::AlignHCenter | Qt::AlignVCenter,
               L10n::ui(QStringLiteral("2027 年度工作总结")));
    y += 36.0;
    p.setFont(uiFont(10));
    p.setPen(QColor(0x7a, 0x82, 0x8c));
    p.drawText(QRectF(page.left() + padX, y, textW, 18.0), Qt::AlignHCenter | Qt::AlignVCenter,
               L10n::ui(QStringLiteral("市场部 · 内部资料")));
    y += 34.0;

    auto drawSection = [&](const QString &heading, const QString &body) {
        p.setFont(uiFont(13, true));
        p.setPen(QColor(0x2b, 0x35, 0x40));
        p.drawText(QRectF(page.left() + padX, y, textW, 22.0), Qt::AlignVCenter | Qt::AlignLeft, heading);
        y += 26.0;
        p.setFont(uiFont(11));
        p.setPen(QColor(0x4d, 0x55, 0x5f));
        const QRectF box(page.left() + padX, y, textW, 1000.0);
        const QRectF br = p.boundingRect(box, Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, body);
        p.drawText(QRectF(page.left() + padX, y, textW, qMin<qreal>(110.0, br.height() + 4.0)),
                   Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, body);
        y += qMin<qreal>(110.0, br.height() + 4.0) + 18.0;
        if (y > page.bottom() - 80.0)
            return;
    };
    if (y < page.bottom() - 80.0)
        drawSection(L10n::ui(QStringLiteral("一、本季度主要工作")),
                    L10n::ui(QStringLiteral("本季度围绕年度目标，持续推进重点项目落地，整体业务保持稳中向好。团队完成核心产品迭代 3 次，优化重点流程 5 项，客户满意度较上季度提升 6.8%。")));
    if (y < page.bottom() - 80.0)
        drawSection(L10n::ui(QStringLiteral("二、存在的问题与不足")),
                    L10n::ui(QStringLiteral("部分项目复盘不够及时，跨部门协作的信息同步仍有提升空间；后续将通过周例会纪要和任务看板及时跟踪，确保问题闭环。")));
    if (y < page.bottom() - 80.0)
        drawSection(L10n::ui(QStringLiteral("三、下季度工作计划")),
                    L10n::ui(QStringLiteral("继续聚焦核心业务，完善数据口径与过程管理，按计划推进重点版本上线，并做好人员分工与风险预案。")));
    if (y < page.bottom() - 80.0)
        drawSection(L10n::ui(QStringLiteral("四、需要协调的事项")),
                    L10n::ui(QStringLiteral("请相关部门协助确认下季度预算与资源排期，便于项目按节点推进。")));
    p.setFont(uiFont(11));
    p.setPen(QColor(0x5b, 0x64, 0x6e));
    p.drawText(QRectF(page.left() + padX, page.bottom() - 34.0, textW, 20.0), Qt::AlignVCenter | Qt::AlignRight,
               L10n::ui(QStringLiteral("2027 年 1 月")));

    // 底部状态栏
    const QRectF status(r.left(), r.bottom() - 24.0, r.width(), 24.0);
    p.fillRect(status, QColor(0x2b, 0x57, 0x9a));
    p.setFont(uiFont(10));
    p.setPen(QColor(255, 255, 255, 220));
    p.drawText(QRectF(status.left() + 16.0, status.top(), 360.0, status.height()), Qt::AlignVCenter | Qt::AlignLeft,
               L10n::ui(QStringLiteral("第 1 页，共 3 页       字数：1,286")));
    p.drawText(QRectF(status.right() - 220.0, status.top(), 204.0, status.height()), Qt::AlignVCenter | Qt::AlignRight,
               L10n::ui(QStringLiteral("中文(中国)       100%")));
    p.restore();
}

// =====================================================================
// 绘制：漫画舞台
// =====================================================================

QVector<int> ReadingWindow::spreadPages(int pageIndex) const
{
    QVector<int> pages;
    const int pc = m_comic.pageCount();
    if (!m_isComic || pc <= 0)
        return pages;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(qBound(0, pageIndex, pc - 1));
        pages.append(sp.first);
        if (sp.second >= 0)
            pages.append(sp.second);
    } else {
        pages.append(qBound(0, pageIndex, pc - 1));
    }
    return pages;
}

int ReadingWindow::canonicalSpreadStart(int pageIndex) const
{
    const int pc = m_comic.pageCount();
    if (!m_isComic || pc <= 0)
        return 0;
    const int page = qBound(0, pageIndex, pc - 1);
    if (m_comicMode == ComicMode::Double)
        return comicSpread(page).first;
    return page;
}

void ReadingWindow::applySpreadTone(SpreadEntry &e) const
{
    if (e.base.isNull())
        return;
    if (e.toneBr == m_readingBrightness && e.toneCt == m_readingContrast
            && e.toneBg == m_stageBgColor && !e.pix.isNull())
        return;
    const bool neutral = (m_readingBrightness == 100 && m_readingContrast == 100);
    // 中性色调下底图透明区域直接露出舞台底色，换底色不需要重新生成 pixmap
    if (neutral && !e.pix.isNull() && e.toneBr == 100 && e.toneCt == 100) {
        e.toneBg = m_stageBgColor;
        return;
    }
    const QImage toned = applyReadingTone(e.base, m_readingBrightness, m_readingContrast, m_stageBgColor);
    QPixmap pm = QPixmap::fromImage(toned);
    pm.setDevicePixelRatio(e.dpr > 0.0 ? e.dpr : 1.0);
    e.pix = pm;
    e.toneBr = m_readingBrightness;
    e.toneCt = m_readingContrast;
    e.toneBg = m_stageBgColor;
}

void ReadingWindow::applyThumbTone(ThumbEntry &e) const
{
    if (e.base.isNull())
        return;
    if (e.toneBr == m_readingBrightness && e.toneCt == m_readingContrast && e.toneBg == m_stageBgColor
            && !e.pix.isNull())
        return;
    const QImage toned = applyReadingTone(e.base, m_readingBrightness, m_readingContrast, m_stageBgColor);
    QPixmap pm = QPixmap::fromImage(toned);
    pm.setDevicePixelRatio(e.dpr > 0.0 ? e.dpr : 1.0);
    e.pix = pm;
    e.toneBr = m_readingBrightness;
    e.toneCt = m_readingContrast;
    e.toneBg = m_stageBgColor;
}

void ReadingWindow::applyScaledTone(ScaledEntry &e) const
{
    if (e.base.isNull())
        return;
    if (e.toneBr == m_readingBrightness && e.toneCt == m_readingContrast && e.toneBg == m_stageBgColor
            && !e.pix.isNull())
        return;
    const bool neutral = (m_readingBrightness == 100 && m_readingContrast == 100);
    if (neutral && !e.pix.isNull() && e.toneBr == 100 && e.toneCt == 100) {
        e.toneBg = m_stageBgColor;
        return;
    }
    const QImage toned = applyReadingTone(e.base, m_readingBrightness, m_readingContrast, m_stageBgColor);
    QPixmap pm = QPixmap::fromImage(toned);
    pm.setDevicePixelRatio(e.dpr > 0.0 ? e.dpr : 1.0);
    e.pix = pm;
    e.toneBr = m_readingBrightness;
    e.toneCt = m_readingContrast;
    e.toneBg = m_stageBgColor;
}

bool ReadingWindow::spreadReady(int start) const
{
    const auto it = m_spreadCache.constFind(start);
    return it != m_spreadCache.constEnd() && !it.value().failed && !it.value().lowRes
            && it.value().epoch == m_renderEpoch;
}

bool ReadingWindow::spreadPreviewReady(int start) const
{
    const auto it = m_spreadCache.constFind(start);
    return it != m_spreadCache.constEnd() && !it.value().failed && it.value().lowRes
            && it.value().epoch == m_renderEpoch;
}

ReadingWindow::SpreadEntry *ReadingWindow::spreadEntry(int start)
{
    auto it = m_spreadCache.find(start);
    if (it == m_spreadCache.end())
        return nullptr;
    applySpreadTone(it.value());
    return &it.value();
}

QSet<int> ReadingWindow::protectedSpreadStarts() const
{
    QSet<int> keep;
    if (!m_isComic || m_comic.pageCount() <= 0 || m_comicMode == ComicMode::Scroll)
        return keep;
    keep.insert(canonicalSpreadStart(m_pageIndex));
    if (m_pagedShownStart >= 0)
        keep.insert(m_pagedShownStart);
    if (m_flipActive && m_flipFromPage >= 0)
        keep.insert(m_flipFromPage);
    return keep;
}

void ReadingWindow::trimSpreadCache()
{
    const int limit = m_settings ? qBound(4, m_settings->preloadPages() + 2, 8) : kSpreadCacheLimit;
    if (m_spreadCache.size() <= limit)
        return;
    const QSet<int> keep = protectedSpreadStarts();
    for (int i = 0; i < m_spreadOrder.size() && m_spreadCache.size() > limit; ) {
        const int start = m_spreadOrder.at(i);
        if (keep.contains(start)) {
            ++i;
            continue;
        }
        m_spreadCache.remove(start);
        m_spreadOrder.removeAt(i);
    }
}

void ReadingWindow::insertSpreadEntry(const SpreadEntry &entry)
{
    const int start = entry.start;
    m_spreadCache.insert(start, entry);
    m_spreadOrder.removeAll(start);
    m_spreadOrder.append(start);
    trimSpreadCache();
}

void ReadingWindow::drawSpreadEntry(QPainter &p, const SpreadEntry &entry, const QPointF &offset, qreal opacity,
                                    qreal scale, const Palette &) const
{
    if (entry.pix.isNull() || entry.logicalSize.isEmpty() || opacity <= 0.001 || m_stageRect.isEmpty())
        return;
    const QRectF stage = m_stageRect;
    const QSizeF sz = entry.logicalSize;
    const double sc = qMax(0.05, scale);
    const QSizeF shown(sz.width() * sc, sz.height() * sc);
    // 缩放预览时以「内容中心 + pan」为基准缩放，pan 保持逻辑像素不随预览比例漂移，
    // 这样鼠标锚点缩放与设置面板中心缩放在拖动过程中和清晰版落定后位置一致
    const QPointF topLeft(stage.left() + (stage.width() - shown.width()) / 2.0 + m_pan.x() + offset.x(),
                          stage.top() + (stage.height() - shown.height()) / 2.0 + m_pan.y() + offset.y());
    p.save();
    p.setOpacity(qBound(0.0, opacity, 1.0));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (entry.lowRes) {
        // 低清预览按目标显示尺寸整体拉伸铺开，先以柔和模糊画面占位，清晰帧到达后原地替换
        p.drawPixmap(QRectF(qRound(topLeft.x()), qRound(topLeft.y()), shown.width(), shown.height()),
                     entry.pix, QRectF(QPointF(0.0, 0.0), QSizeF(entry.pix.size())));
    } else if (std::abs(sc - 1.0) > 0.0001) {
        p.translate(qRound(topLeft.x()), qRound(topLeft.y()));
        p.scale(sc, sc);
        p.drawPixmap(QPointF(0.0, 0.0), entry.pix);
    } else {
        p.drawPixmap(QPointF(qRound(topLeft.x()), qRound(topLeft.y())), entry.pix);
    }
    p.restore();
}

void ReadingWindow::drawStageLoading(QPainter &p, bool withText, const Palette &pal) const
{
    if (!withText || m_stageRect.isEmpty())
        return;
    const int cur = canonicalSpreadStart(m_pageIndex);
    const QString label = pageLabelForSpread(cur);
    const QString tip = label.isEmpty()
            ? L10n::ui(QStringLiteral("正在载入…"))
            : L10n::ui(QStringLiteral("正在载入 %1…")).arg(label);
    drawLoadingIndicator(p, tip, pal);
}

void ReadingWindow::drawLoadingIndicator(QPainter &p, const QString &text, const Palette &pal) const
{
    Q_UNUSED(pal);
    if (m_stageRect.isEmpty())
        return;
    const QString shown = text.trimmed().isEmpty() ? L10n::ui(QStringLiteral("正在载入…")) : text;
    const QFont f = uiFont(12, true);
    const QFontMetricsF fm(f);
    const qreal maxTextW = qMax(40.0, qMin(280.0, m_stageRect.width() - 150.0));
    const QString elided = fm.elidedText(shown, Qt::ElideRight, maxTextW);
    const qreal textW = fm.horizontalAdvance(elided);
    const qreal spinnerD = 18.0;
    const qreal padLeft = 18.0;
    const qreal padRight = 18.0;
    const qreal gap = 9.0;
    const qreal pillW = padLeft + spinnerD + gap + textW + padRight;
    const qreal pillH = 44.0;
    const QRectF pill(m_stageRect.center().x() - pillW / 2.0,
                      m_stageRect.center().y() - pillH / 2.0, pillW, pillH);
    p.save();
    QPainterPath plate;
    plate.addRoundedRect(pill, pillH / 2.0, pillH / 2.0);
    p.fillPath(plate, QColor(0x20, 0x1d, 0x1a, 214));
    p.setPen(QPen(QColor(255, 255, 255, 28), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(plate);

    // 转圈：淡色底环 + 一段亮色弧，约 0.9 秒一圈，顺时针匀速旋转
    const qint64 elapsed = m_spinClock.isValid() ? m_spinClock.elapsed() : 0;
    const qreal angle = (double(elapsed % 900) / 900.0) * 360.0;
    const QPointF sc(pill.left() + padLeft + spinnerD / 2.0, pill.center().y());
    const QRectF ring(-spinnerD / 2.0, -spinnerD / 2.0, spinnerD, spinnerD);
    p.save();
    p.translate(sc);
    p.rotate(angle);
    p.setPen(QPen(QColor(255, 255, 255, 46), 2.3, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(ring, 0, 360 * 16);
    p.setPen(QPen(QColor(0xf4, 0xf0, 0xe6, 245), 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(ring, 0, -250 * 16);
    p.restore();

    const QRectF textRect(pill.left() + padLeft + spinnerD + gap, pill.top(),
                          textW + 2.0, pill.height());
    p.setFont(f);
    p.setPen(QColor(0xf4, 0xf0, 0xe6, 240));
    p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
    p.restore();
}

void ReadingWindow::syncLoadingSpinner(bool visible)
{
    if (!m_spinTimer)
        return;
    if (visible) {
        if (!m_spinTimer->isActive()) {
            m_spinClock.restart();
            m_spinTimer->start();
        }
    } else if (m_spinTimer->isActive()) {
        m_spinTimer->stop();
    }
}

void ReadingWindow::startFlipAnimation(int fromPage, int direction, bool jumpStyle)
{
    Q_UNUSED(direction);
    if (m_comicMode == ComicMode::Scroll || m_stageRect.isEmpty()) {
        stopFlipAnimation();
        return;
    }
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    const int target = canonicalSpreadStart(m_pageIndex);
    const auto it = m_spreadCache.constFind(target);
    if (it == m_spreadCache.constEnd() || it.value().failed) {
        // 目标跨页还没渲染好：不启动动画，保持旧页，等后台结果回来再平滑过渡
        stopFlipAnimation();
        return;
    }
    m_flipFromPage = fromPage < 0 ? -1 : canonicalSpreadStart(fromPage);
    if (m_flipFromPage < 0 || m_flipFromPage == target) {
        stopFlipAnimation();
        return;
    }
    m_flipJumpStyle = jumpStyle;
    m_flipProgress = 0.0;
    m_flipActive = true;
    m_flipClock.restart();
    if (m_flipTimer && !m_flipTimer->isActive())
        m_flipTimer->start();
}

void ReadingWindow::startEnterAnimation(int targetStart)
{
    // 首次出现直接落定：打开书籍 / 重新布局时不播整屏淡入，避免一打开就晃一下
    Q_UNUSED(targetStart);
    stopFlipAnimation();
    if (m_ready && m_isComic && m_comicMode != ComicMode::Scroll)
        m_pagedShownStart = canonicalSpreadStart(m_pageIndex);
    update();
}

void ReadingWindow::stopFlipAnimation()
{
    if (m_flipTimer)
        m_flipTimer->stop();
    m_flipActive = false;
    m_flipProgress = 0.0;
    m_flipFromPage = -1;
}

void ReadingWindow::tickFlipAnimation()
{
    if (!m_flipActive) {
        if (m_flipTimer)
            m_flipTimer->stop();
        return;
    }
    const int duration = m_flipJumpStyle ? kJumpMs : kFlipMs;
    const double t = qBound(0.0, double(m_flipClock.elapsed()) / double(duration), 1.0);
    m_flipProgress = t;
    if (t >= 1.0) {
        m_flipActive = false;
        if (m_flipTimer)
            m_flipTimer->stop();
        m_pagedShownStart = canonicalSpreadStart(m_pageIndex);
        trimSpreadCache();
    }
    update();
}

void ReadingWindow::beginModeGhost()
{
    // 在切换模式之前把当前舞台画面拍成快照：切换瞬间旧画面原地顶住，新模式首帧就绪后淡出，
    // 避免双页↔卷轴这类缓存不通用的情况露出空舞台（此前切卷轴会闪约 100ms 黑底）。
    if (!m_ready || !m_isComic || m_stageRect.isEmpty() || m_slackMode)
        return;
    const qreal dpr = devicePixelRatioF();
    const QSize px(qMax(1, qCeil(m_stageRect.width() * dpr)),
                   qMax(1, qCeil(m_stageRect.height() * dpr)));
    QImage img(px, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    QPainter gp(&img);
    gp.setRenderHint(QPainter::Antialiasing, true);
    gp.setRenderHint(QPainter::SmoothPixmapTransform, true);
    gp.translate(-m_stageRect.topLeft());
    const Palette pal = palette();
    gp.fillRect(m_stageRect, pal.stageBg);
    paintComic(gp, pal);
    gp.end();
    m_modeGhost = QPixmap::fromImage(img);
    m_modeGhostActive = !m_modeGhost.isNull();
    m_modeGhostReleasing = false;
    if (m_modeGhostTimer)
        m_modeGhostTimer->stop();
    if (m_modeGhostActive)
        m_modeGhostClock.restart();
}

void ReadingWindow::clearModeGhost()
{
    if (m_modeGhostTimer)
        m_modeGhostTimer->stop();
    m_modeGhostActive = false;
    m_modeGhostReleasing = false;
    m_modeGhost = QPixmap();
}

bool ReadingWindow::modeFrameReady()
{
    if (!m_isComic || m_comic.pageCount() <= 0)
        return true;
    if (m_comicMode == ComicMode::Scroll) {
        if (m_scrollMetricsDirty || m_scrollHeights.isEmpty())
            return false;
        const int cur = qBound(0, m_pageIndex, m_comic.pageCount() - 1);
        if (m_failedPages.contains(cur))
            return true;
        const QSize target(qMax(1, qRound(m_scrollDisplayW)), qMax(1, qRound(m_scrollHeights.value(cur, 0.0))));
        if (target.height() <= 1)
            return true;
        const qreal dpr = devicePixelRatioF();
        for (const ScaledEntry &e : m_scaledCache) {
            if (e.page == cur && e.target == target && qFuzzyCompare(e.dpr, dpr) && e.epoch == m_renderEpoch)
                return true;
        }
        return false;
    }
    const int start = canonicalSpreadStart(m_pageIndex);
    const auto it = m_spreadCache.constFind(start);
    if (it == m_spreadCache.constEnd())
        return false;
    return it.value().failed || it.value().epoch == m_renderEpoch;
}

void ReadingWindow::paintModeGhost(QPainter &p)
{
    if (!m_modeGhostActive)
        return;
    if (m_modeGhost.isNull()) {
        clearModeGhost();
        return;
    }
    if (!m_modeGhostReleasing) {
        // 新首帧还没到：旧画面保持原样顶住；极端情况下最多顶 1.5s，之后也强制淡出
        if (!modeFrameReady() && m_modeGhostClock.elapsed() < 1500) {
            p.save();
            p.setClipRect(m_stageRect);
            p.drawPixmap(m_stageRect.topLeft(), m_modeGhost);
            p.restore();
            return;
        }
        m_modeGhostReleasing = true;
        m_modeGhostClock.restart();
        if (m_modeGhostTimer && !m_modeGhostTimer->isActive())
            m_modeGhostTimer->start();
    }
    constexpr double kFadeMs = 160.0;
    const double t = qBound(0.0, double(m_modeGhostClock.elapsed()) / kFadeMs, 1.0);
    if (t >= 1.0) {
        clearModeGhost();
        return;
    }
    const double fade = 1.0 - t * t * (3.0 - 2.0 * t);
    p.save();
    p.setClipRect(m_stageRect);
    p.setOpacity(fade);
    p.drawPixmap(m_stageRect.topLeft(), m_modeGhost);
    p.restore();
}

void ReadingWindow::showCurrentPagedSpread(int flipDir)
{
    if (!m_isComic || m_comicMode == ComicMode::Scroll)
        return;
    const int target = canonicalSpreadStart(m_pageIndex);
    // 如果上一段过渡还没播完就被新翻页打断，就从上一段的目标页继续，
    // 而不是退回更早的旧页，快速连翻时观感更连续
    if (m_flipActive)
        stopFlipAnimation();
    if (m_waitHintTimer)
        m_waitHintTimer->stop();
    m_showWaitHint = false;

    const auto targetIt = m_spreadCache.constFind(target);
    if (targetIt != m_spreadCache.constEnd() && !targetIt.value().failed
            && targetIt.value().epoch == m_renderEpoch) {
        const int shown = m_pagedShownStart;
        if (shown >= 0 && shown != target) {
            const auto shownIt = m_spreadCache.constFind(shown);
            if (shownIt != m_spreadCache.constEnd() && !shownIt.value().failed) {
                const bool adjacent = qAbs(target - shown) <= (m_comicMode == ComicMode::Double ? 2 : 1);
                const int dir = flipDir != 0 ? flipDir : (target > shown ? 1 : -1);
                startFlipAnimation(shown, dir, !adjacent);
            }
            m_pagedShownStart = target;
        } else if (shown < 0) {
            m_pagedShownStart = target;
            startEnterAnimation(target);
        } else if (shown == target) {
            m_pagedShownStart = target;
        }
        update();
        return;
    }

    // 目标跨页还没就绪：画面保持在上一个已经显示的跨页 / 旧 epoch 的过渡帧上，等后台渲染完成后自动过渡
    if (m_pagedShownStart >= 0 && m_pagedShownStart != target
            && m_spreadCache.contains(m_pagedShownStart) && m_waitHintTimer)
        m_waitHintTimer->start();
    ensureSpreadRender(target, true);
    update();
}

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
            const QRectF target(x0, stage.top() + top - m_scrollY, m_scrollDisplayW, h);
            const QPixmap pm = scrollScaledPage(i, QSize(wpx, qMax(1, qRound(h))));
            if (!pm.isNull()) {
                // 过渡帧（旧尺寸/旧底色）按当前槽位铺放，新帧到达前画面不空
                p.drawPixmap(target, pm, QRectF(QPointF(0.0, 0.0), pm.deviceIndependentSize()));
            } else if (m_failedPages.contains(i)) {
                drawBrokenPage(p, target, i, pal.stageText, pal.stageMuted);
            } else {
                // 后台正在解码：先画一块极淡的占位，别让卷轴滚动被同步解码卡住
                QPainterPath pp;
                pp.addRoundedRect(target.adjusted(1, 1, -1, -1), 4.0, 4.0);
                p.fillPath(pp, QColor(pal.stageText.red(), pal.stageText.green(), pal.stageText.blue(), 12));
            }
        }
        p.restore();
        return;
    }

    // ---- 单页 / 双页：画面贴满舞台，上下 / 左右都不留白边 ----
    const int curStart = canonicalSpreadStart(m_pageIndex);
    // 任意一张底图都按它与当前缩放的差值做原位预览缩放：
    // 刚缩放完或缩放后立刻切页时，旧页 / 旧 epoch 预载帧都保持当前比例，不会瞬间缩回 100%
    auto entryPreviewScale = [this](const SpreadEntry *e) {
        double s = 1.0;
        if (e && e->zoom > 0.01 && std::abs(m_zoom - e->zoom) > 0.002)
            s = qBound(0.2, m_zoom / e->zoom, 5.0);
        return s;
    };
    bool loadingDrawn = false;
    if (m_flipActive) {
        const SpreadEntry *newE = spreadEntry(curStart);
        const SpreadEntry *oldE = m_flipFromPage >= 0 ? spreadEntry(m_flipFromPage) : nullptr;
        if (newE && !newE->failed) {
            const qreal t = qBound(0.0, m_flipProgress, 1.0);
            auto smoothStep = [](qreal v) {
                v = qBound(0.0, v, 1.0);
                return v * v * (3.0 - 2.0 * v);
            };
            // 参考 CDisplayEx 的 In-place 与电子墨水阅读器的建议：翻页不位移、不缩放、不经过空背景，
            // 旧页原位垫底，新页在原位快速交叉淡入（ease-out），明暗不先降后升，长时间连续阅读不晃眼。
            const qreal in = 1.0 - std::pow(1.0 - t, 3.0);
            // 旧页一直保持到新页几乎完全覆盖，只在最后 22% 收尾淡出，避免不同宽高比（封面 / 双页）时边缘硬切
            const qreal out = 1.0 - smoothStep((t - 0.78) / 0.22);
            if (oldE && !oldE->failed && out > 0.001)
                drawSpreadEntry(p, *oldE, QPointF(), out, entryPreviewScale(oldE), pal);
            drawSpreadEntry(p, *newE, QPointF(), in, entryPreviewScale(newE), pal);
        } else if (oldE && !oldE->failed) {
            drawSpreadEntry(p, *oldE, QPointF(), 1.0, entryPreviewScale(oldE), pal);
        } else {
            drawStageLoading(p, true, pal);
            loadingDrawn = true;
        }
    } else if (const SpreadEntry *curE = spreadEntry(curStart);
               curE && (curE->epoch == m_renderEpoch || m_pagedShownStart == curStart)) {
        if (curE->failed) {
            p.save();
            p.setFont(uiFont(12));
            p.setPen(pal.stageMuted);
            p.drawText(stage, Qt::AlignCenter, L10n::ui(QStringLiteral("这一页无法显示")));
            p.restore();
        } else {
            // 缩放滑条拖动 / 快捷键缩放时不等后台重渲染：先用当前底图按缩放比例原位缩放预览，松手后再出清晰版
            drawSpreadEntry(p, *curE, QPointF(), 1.0, entryPreviewScale(curE), pal);
        }
    } else if (m_pagedShownStart >= 0 && m_pagedShownStart != curStart) {
        // 远页还在后台解码（或目标页只有旧 epoch 的预载帧）：把上一页按当前缩放稳稳留在画面上，
        // 绝不拿过期目标帧充数，也不退回 100% 比例或白屏硬切
        const SpreadEntry *oldE = spreadEntry(m_pagedShownStart);
        if (oldE && !oldE->failed)
            drawSpreadEntry(p, *oldE, QPointF(), 1.0, entryPreviewScale(oldE), pal);
        else {
            drawStageLoading(p, true, pal);
            loadingDrawn = true;
        }
    } else {
        drawStageLoading(p, true, pal);
        loadingDrawn = true;
    }

    // 切页等远页解码超过延迟阈值后，在画面正中央叠一个转圈 + 页码提示（旧页仍留在下面作过渡）；
    // 设置重渲染 / 缩放已有旧 epoch 底图时不会进入这里，因此不会闪提示
    if (!m_flipActive && !loadingDrawn && m_showWaitHint && !spreadReady(curStart)
            && !spreadPreviewReady(curStart)) {
        const QString label = pageLabelForSpread(curStart);
        const QString tip = label.isEmpty()
                ? L10n::ui(QStringLiteral("正在载入…"))
                : L10n::ui(QStringLiteral("正在载入 %1…")).arg(label);
        drawLoadingIndicator(p, tip, pal);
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
    if (m_comicMode != ComicMode::Scroll) {
        // 单页 / 双页的显示尺寸已经由后台渲染结果给出，不再为了排版在 GUI 线程解压取尺寸；
        // 若底图仍是上一轮尺寸（缩放 / 重新布局的过渡预览期），按 m_zoom / entry.zoom 换算成当前显示尺寸
        auto scaledLogical = [this](const SpreadEntry *e, QSizeF *out) {
            if (!e || e->logicalSize.isEmpty())
                return false;
            const double s = e->zoom > 0.01 ? (m_zoom / e->zoom) : 1.0;
            *out = e->logicalSize * s;
            return true;
        };
        const int start = canonicalSpreadStart(m_pageIndex);
        QSizeF out;
        if (scaledLogical(spreadEntry(start), &out))
            return out;
        if (m_pagedShownStart >= 0 && scaledLogical(spreadEntry(m_pagedShownStart), &out))
            return out;
        return QSizeF(m_stageRect.width() * m_zoom, m_stageRect.height() * m_zoom);
    }
    QVector<int> pages;
    pages.append(qBound(0, m_pageIndex, m_comic.pageCount() - 1));
    const double gap = double(m_pageGap);
    double nativeW = 0.0;
    double nativeH = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        nativeW += qMax(1, sz.width());
        nativeH = qMax(nativeH, double(qMax(1, sz.height())));
    }
    const double fit = qMin(m_stageRect.width() / qMax(1.0, nativeW),
                            m_stageRect.height() / qMax(1.0, nativeH)) * m_zoom;
    double totalW = 0.0;
    double maxH = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        totalW += qMax(1, qRound(sz.width() * fit));
        maxH = qMax(maxH, double(qMax(1, qRound(sz.height() * fit))));
    }
    Q_UNUSED(gap);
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

QString ReadingWindow::scaledCacheKey(int page, const QSize &target, qreal dpr) const
{
    return QStringLiteral("%1|%2|%3|%4|%5").arg(m_renderEpoch).arg(page)
            .arg(target.width()).arg(target.height()).arg(qRound(dpr * 1000.0));
}

void ReadingWindow::clearThumbCache()
{
    if (m_thumbHoverTimer)
        m_thumbHoverTimer->stop();
    m_thumbHoverActive = false;
    m_thumbCache.clear();
    m_thumbOrder.clear();
    m_thumbFailedKeys.clear();
    m_thumbInFlightKey = -1;
    m_thumbWantedKey = -1;
    m_thumbWantedPages.clear();
    ++m_thumbSerial;
}

void ReadingWindow::resetComicRendering()
{
    clearModeGhost();
    ++m_renderEpoch;
    if (m_taskEpoch)
        m_taskEpoch->store(m_renderEpoch, std::memory_order_relaxed);
    ++m_preloadJobId;
    m_preloadPending = false;
    m_pendingSpreadStarts.clear();
    m_pendingPreviewStarts.clear();
    m_pendingScaledKeys.clear();
    m_spreadCache.clear();
    m_spreadOrder.clear();
    m_scaledCache.clear();
    m_preloadQueue.clear();
    m_preloadSpreads.clear();
    if (m_waitHintTimer)
        m_waitHintTimer->stop();
    syncLoadingSpinner(false);
    m_showWaitHint = false;
    clearThumbCache();
}

void ReadingWindow::invalidateScaledCache()
{
    // 关键：布局 / 缩放 / 页间距 / 模式变化时只递增 epoch 并取消在途任务，
    // 不立刻清空两个画面缓存——旧 epoch 的条目留着当过渡底图，新结果回来原位替换，
    // 期间绝不画空白载入占位（这是此前改任何设置都一闪一闪的根因）。
    stopFlipAnimation();
    ++m_renderEpoch;
    if (m_taskEpoch)
        m_taskEpoch->store(m_renderEpoch, std::memory_order_relaxed);
    ++m_preloadJobId;
    m_preloadPending = false;
    m_pendingSpreadStarts.clear();
    m_pendingPreviewStarts.clear();
    m_pendingScaledKeys.clear();
    m_preloadQueue.clear();
    m_preloadSpreads.clear();
    if (m_waitHintTimer)
        m_waitHintTimer->stop();
    syncLoadingSpinner(false);
    m_showWaitHint = false;
    m_flipFromPage = -1;
    if (m_isComic && m_comic.pageCount() > 0 && m_comicMode != ComicMode::Scroll) {
        const int cur = canonicalSpreadStart(m_pageIndex);
        if (m_spreadCache.contains(cur))
            m_pagedShownStart = cur;
        // 若当前跨页还没有任何旧帧（例如切换单双页后 canonical 变化），保留 m_pagedShownStart 让上一张图继续顶着
    } else if (m_comicMode == ComicMode::Scroll) {
        m_pagedShownStart = -1;
    }
}

QPixmap ReadingWindow::scrollScaledPage(int page, const QSize &target)
{
    const qreal dpr = devicePixelRatioF();
    int staleIndex = -1;
    // 1) 当前 epoch、尺寸完全匹配的缓存：直接复用
    for (int i = 0; i < m_scaledCache.size(); ++i) {
        ScaledEntry &e = m_scaledCache[i];
        if (e.page == page && e.target == target && qFuzzyCompare(e.dpr, dpr) && e.epoch == m_renderEpoch) {
            applyScaledTone(e);
            if (i != m_scaledCache.size() - 1) {
                const ScaledEntry hit = e;
                m_scaledCache.removeAt(i);
                m_scaledCache.append(hit);
            }
            return m_scaledCache.last().pix;
        }
        // 2) 旧 epoch 的同一页（同尺寸优先）留作过渡底图，避免缩放 / 调色 / 改间距时闪白
        if (e.page == page && qFuzzyCompare(e.dpr, dpr)) {
            if (staleIndex < 0 || e.target == target)
                staleIndex = i;
        }
    }
    if (m_failedPages.contains(page) || target.isEmpty())
        return QPixmap();
    const QString key = scaledCacheKey(page, target, dpr);
    if (!m_pendingScaledKeys.contains(key))
        submitScaledRender(page, target, false);
    if (staleIndex >= 0) {
        applyScaledTone(m_scaledCache[staleIndex]);
        QPixmap pm = m_scaledCache.at(staleIndex).pix;
        if (staleIndex != m_scaledCache.size() - 1) {
            const ScaledEntry hit = m_scaledCache.at(staleIndex);
            m_scaledCache.removeAt(staleIndex);
            m_scaledCache.append(hit);
        }
        return pm;
    }
    return QPixmap();
}

void ReadingWindow::submitScaledRender(int page, const QSize &target, bool preload)
{
    if (!m_renderSeries || !m_isComic || m_comic.pageCount() <= 0 || target.isEmpty())
        return;
    const qreal dpr = devicePixelRatioF();
    const QString key = scaledCacheKey(page, target, dpr);
    if (m_pendingScaledKeys.contains(key) || m_failedPages.contains(page))
        return;
    m_pendingScaledKeys.insert(key);

    const quint64 epoch = m_renderEpoch;
    quint64 jobId = 0;
    if (preload) {
        jobId = ++m_preloadJobId;
        m_preloadPending = true;
    }
    const auto series = m_renderSeries;
    const auto cancel = m_cancelFlag;
    const auto taskEpoch = m_taskEpoch;
    const QSize px(qMax(1, qRound(target.width() * dpr)), qMax(1, qRound(target.height() * dpr)));

    auto *watcher = new QFutureWatcher<ScaledRenderResult>(this);
    connect(watcher, &QFutureWatcher<ScaledRenderResult>::finished, this, [this, watcher, epoch] {
        const ScaledRenderResult r = watcher->result();
        watcher->deleteLater();
        if (r.epoch != m_renderEpoch)
            return;
        handleScaledResult(r);
    });
    watcher->setFuture(QtConcurrent::run(preload ? m_preloadPool : m_renderPool,
                                         [series, cancel, taskEpoch, page, target, dpr, px, epoch, jobId, preload, key]() {
        ScaledRenderResult r;
        r.epoch = epoch;
        r.preloadJobId = jobId;
        r.page = page;
        r.target = target;
        r.dpr = dpr;
        r.preload = preload;
        r.key = key;
        auto cancelled = [&cancel, &taskEpoch, epoch]() {
            return (cancel && cancel->load(std::memory_order_relaxed))
                    || (taskEpoch && taskEpoch->load(std::memory_order_relaxed) != epoch);
        };
        if (!series || cancelled())
            return r;
        QString err;
        QImage img = series->image(page, &err);
        if (img.isNull() || cancelled()) {
            r.failed = img.isNull();
            return r;
        }
        r.nativeSize = img.size();
        // 只缩放，不调色：亮度 / 对比度 / 底色由 GUI 侧从底图即时重算，拖动滑条和滚动时都能立刻反馈
        r.image = img.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        return r;
    }));
}

void ReadingWindow::handleScaledResult(const ScaledRenderResult &r)
{
    m_pendingScaledKeys.remove(r.key);
    if (r.failed) {
        m_failedPages.insert(r.page);
        if (m_comicMode == ComicMode::Scroll)
            update();
    } else if (!r.image.isNull()) {
        if (r.nativeSize.isValid() && !r.nativeSize.isEmpty())
            m_pageSizes.insert(r.page, r.nativeSize);
        ScaledEntry entry;
        entry.page = r.page;
        entry.target = r.target;
        entry.dpr = r.dpr;
        entry.epoch = r.epoch;
        entry.base = r.image;
        applyScaledTone(entry);
        for (int i = 0; i < m_scaledCache.size(); ++i) {
            const ScaledEntry &e = m_scaledCache.at(i);
            if (e.page == r.page && e.target == r.target && qFuzzyCompare(e.dpr, r.dpr)) {
                m_scaledCache.removeAt(i);
                break;
            }
        }
        if (m_scaledCache.size() >= kScrollScaledLimit)
            m_scaledCache.removeFirst();
        m_scaledCache.append(entry);
        if (m_comicMode == ComicMode::Scroll)
            update();
    }
    if (r.preload && r.preloadJobId == m_preloadJobId) {
        m_preloadPending = false;
        pumpPreload();
    }
}

void ReadingWindow::submitPagedRender(int start, bool preload)
{
    if (!m_renderSeries || !m_ready || m_stageRect.isEmpty() || !m_isComic
            || m_comicMode == ComicMode::Scroll)
        return;
    if (m_pendingSpreadStarts.contains(start) || spreadReady(start))
        return;
    // 前台翻页：先提交低清模糊预览占位，同时提交清晰帧；清晰帧稍后原地无缝替换
    if (!preload)
        submitPagedJob(start, false, true);
    submitPagedJob(start, preload, false);
}

void ReadingWindow::submitPagedJob(int start, bool preload, bool lowRes)
{
    if (!m_renderSeries || !m_ready || m_stageRect.isEmpty() || !m_isComic
            || m_comicMode == ComicMode::Scroll)
        return;
    if (lowRes) {
        if (spreadReady(start) || spreadPreviewReady(start) || m_pendingPreviewStarts.contains(start))
            return;
        m_pendingPreviewStarts.insert(start);
    } else {
        if (m_pendingSpreadStarts.contains(start) || spreadReady(start))
            return;
        m_pendingSpreadStarts.insert(start);
    }
    const QVector<int> pages = spreadPages(start);
    if (pages.isEmpty()) {
        if (lowRes)
            m_pendingPreviewStarts.remove(start);
        else
            m_pendingSpreadStarts.remove(start);
        return;
    }

    const quint64 epoch = m_renderEpoch;
    quint64 jobId = 0;
    if (preload && !lowRes) {
        jobId = ++m_preloadJobId;
        m_preloadPending = true;
    }
    const auto series = m_renderSeries;
    const auto cancel = m_cancelFlag;
    const auto taskEpoch = m_taskEpoch;
    const QSize stage = m_stageRect.size().toSize();
    const double zoom = m_zoom;
    const int gap = m_pageGap;
    const qreal dpr = devicePixelRatioF();
    // 预览只读低分辨率小图（QImageReader 直接按缩放尺寸解码），清晰帧按目标显示像素解码
    QSize decodeBox;
    if (lowRes) {
        decodeBox = QSize(qMax(1, qRound(420.0 * dpr)), qMax(1, qRound(600.0 * dpr)));
    } else {
        decodeBox = QSize(qBound(1, qRound(stage.width() * zoom * dpr), 8192),
                          qBound(1, qRound(stage.height() * zoom * dpr), 8192));
    }

    auto *watcher = new QFutureWatcher<PagedRenderResult>(this);
    connect(watcher, &QFutureWatcher<PagedRenderResult>::finished, this, [this, watcher, epoch, lowRes] {
        const PagedRenderResult r = watcher->result();
        watcher->deleteLater();
        if (r.epoch != m_renderEpoch)
            return;
        if (lowRes)
            m_pendingPreviewStarts.remove(r.start);
        else
            m_pendingSpreadStarts.remove(r.start);
        if (lowRes && spreadReady(r.start))
            return;
        handlePagedResult(r);
    });
    watcher->setFuture(QtConcurrent::run((preload && !lowRes) ? m_preloadPool : m_renderPool,
                                         [series, cancel, taskEpoch, start, pages, stage, zoom, gap, dpr,
                                          epoch, jobId, preload, lowRes, decodeBox]() {
        PagedRenderResult r;
        r.epoch = epoch;
        r.preloadJobId = jobId;
        r.start = start;
        r.pages = pages;
        r.zoom = zoom;
        r.gap = gap;
        r.dpr = dpr;
        r.preload = preload;
        r.lowRes = lowRes;
        auto cancelled = [&cancel, &taskEpoch, epoch]() {
            return (cancel && cancel->load(std::memory_order_relaxed))
                    || (taskEpoch && taskEpoch->load(std::memory_order_relaxed) != epoch);
        };
        if (!series || stage.isEmpty() || cancelled()) {
            r.failed = !series || stage.isEmpty();
            return r;
        }
        QVector<QImage> imgs;
        QVector<QSize> sizes;
        bool anyOk = false;
        for (int pg : pages) {
            if (cancelled())
                return r;
            QSize native;
            QImage img = series->thumbnail(pg, decodeBox, &native);
            if (img.isNull()) {
                imgs.append(QImage());
                sizes.append(QSize(3, 4));
                r.nativeSizes.append(QSize());
            } else {
                anyOk = true;
                if (!native.isValid() || native.isEmpty())
                    native = img.size();
                imgs.append(img);
                sizes.append(native);
                r.nativeSizes.append(native);
            }
        }
        if (cancelled())
            return r;
        if (!anyOk) {
            r.failed = true;
            return r;
        }
        const double gapD = pages.size() == 2 ? double(qMax(0, gap)) : 0.0;
        double nativeW = gapD;
        double nativeH = 0.0;
        for (const QSize &sz : sizes) {
            nativeW += qMax(1, sz.width());
            nativeH = qMax(nativeH, double(qMax(1, sz.height())));
        }
        const double fit = qMin(double(qMax(1, stage.width())) / qMax(1.0, nativeW),
                                double(qMax(1, stage.height())) / qMax(1.0, nativeH));
        const int gapPx = pages.size() == 2 ? qRound(gapD * dpr) : 0;
        QVector<int> twpx, thpx;
        int maxHpx = 1;
        int totalWpx = gapPx;
        for (const QSize &sz : sizes) {
            const int wpx = qMax(1, qRound(sz.width() * fit * zoom * dpr));
            const int hpx = qMax(1, qRound(sz.height() * fit * zoom * dpr));
            twpx.append(wpx);
            thpx.append(hpx);
            totalWpx += wpx;
            maxHpx = qMax(maxHpx, hpx);
        }
        if (cancelled())
            return r;
        // 逻辑显示尺寸与清晰帧一致；低清预览只把合成图缩小，绘制时再整体拉伸成柔和模糊的占位画面
        const double k = lowRes ? qMin(1.0, 720.0 / double(qMax(totalWpx, maxHpx))) : 1.0;
        const int outGap = qMax(0, qRound(gapPx * k));
        const int outW = qMax(1, qRound(totalWpx * k));
        const int outH = qMax(1, qRound(maxHpx * k));
        const int gapOutScaled = outGap;
        QImage composite(outW, outH, QImage::Format_ARGB32_Premultiplied);
        composite.fill(Qt::transparent);
        QPainter cp(&composite);
        cp.setRenderHint(QPainter::SmoothPixmapTransform, true);
        int x = 0;
        for (int i = 0; i < imgs.size(); ++i) {
            if (cancelled())
                return r;
            const int pw = lowRes ? qMax(1, qRound(twpx.at(i) * k)) : twpx.at(i);
            const int ph = lowRes ? qMax(1, qRound(thpx.at(i) * k)) : thpx.at(i);
            if (!imgs.at(i).isNull()) {
                QImage scaled = imgs.at(i).scaled(pw, ph, Qt::IgnoreAspectRatio,
                                                  Qt::SmoothTransformation);
                const int y = (outH - ph) / 2;
                cp.drawImage(x, y, scaled);
            }
            x += pw + gapOutScaled;
        }
        cp.end();
        r.image = composite;
        r.logicalSize = QSizeF(totalWpx / dpr, maxHpx / dpr);
        if (lowRes)
            r.dpr = 1.0;
        return r;
    }));
}

void ReadingWindow::handlePagedResult(const PagedRenderResult &r)
{
    if (r.lowRes) {
        // 模糊预览：不写失败页标记、不覆盖已到的清晰帧；只作为临时底图先占位
        if (r.failed || r.image.isNull() || spreadReady(r.start))
            return;
        for (int i = 0; i < r.pages.size() && i < r.nativeSizes.size(); ++i) {
            if (r.nativeSizes.at(i).isValid() && !r.nativeSizes.at(i).isEmpty()
                    && !m_pageSizes.contains(r.pages.at(i)))
                m_pageSizes.insert(r.pages.at(i), r.nativeSizes.at(i));
        }
        SpreadEntry e;
        e.start = r.start;
        e.pages = r.pages;
        e.epoch = r.epoch;
        e.base = r.image;
        e.logicalSize = r.logicalSize;
        e.dpr = 1.0;
        e.zoom = r.zoom > 0.01 ? r.zoom : 1.0;
        e.gap = r.gap;
        e.lowRes = true;
        applySpreadTone(e);
        insertSpreadEntry(e);
    } else {
        if (r.failed) {
            for (int pg : r.pages)
                m_failedPages.insert(pg);
            SpreadEntry e;
            e.start = r.start;
            e.pages = r.pages;
            e.epoch = r.epoch;
            e.failed = true;
            insertSpreadEntry(e);
        } else {
            for (int i = 0; i < r.pages.size() && i < r.nativeSizes.size(); ++i) {
                if (r.nativeSizes.at(i).isValid() && !r.nativeSizes.at(i).isEmpty())
                    m_pageSizes.insert(r.pages.at(i), r.nativeSizes.at(i));
                else
                    m_failedPages.insert(r.pages.at(i));
            }
            if (!r.image.isNull()) {
                SpreadEntry e;
                e.start = r.start;
                e.pages = r.pages;
                e.epoch = r.epoch;
                e.base = r.image;
                e.logicalSize = r.logicalSize;
                e.dpr = r.dpr > 0.0 ? r.dpr : devicePixelRatioF();
                e.zoom = r.zoom > 0.01 ? r.zoom : 1.0;
                e.gap = r.gap;
                applySpreadTone(e);
                insertSpreadEntry(e);
            }
        }
    }

    const int cur = canonicalSpreadStart(m_pageIndex);
    if (r.start == cur) {
        if (m_waitHintTimer)
            m_waitHintTimer->stop();
        m_showWaitHint = false;
        const SpreadEntry *e = spreadEntry(cur);
        if (m_flipActive) {
            // 已经在向当前目标过渡（例如快速连翻），不打断现有动画
        } else if (e && e->failed) {
            m_pagedShownStart = cur;
            update();
        } else if (m_pagedShownStart == cur) {
            // 布局 / 亮度 / 缩放变化后的重新渲染：直接替换，不再播一次转场
            clampPan();
            update();
        } else if (m_pagedShownStart < 0) {
            m_pagedShownStart = cur;
            startEnterAnimation(cur);
            update();
        } else {
            const int shown = m_pagedShownStart;
            const auto shownIt = m_spreadCache.constFind(shown);
            if (shownIt != m_spreadCache.constEnd() && !shownIt.value().failed) {
                const bool adjacent = qAbs(cur - shown) <= (m_comicMode == ComicMode::Double ? 2 : 1);
                startFlipAnimation(shown, cur > shown ? 1 : -1, !adjacent);
            }
            m_pagedShownStart = cur;
            clampPan();
            update();
        }
    }

    if (r.preload && r.preloadJobId == m_preloadJobId) {
        m_preloadPending = false;
        pumpPreload();
    }
}

void ReadingWindow::submitThumbRender(int key, const QVector<int> &pages)
{
    if (!m_renderSeries || !m_isComic || pages.isEmpty() || m_thumbInFlightKey >= 0)
        return;
    if (m_thumbFailedKeys.contains(key) || m_thumbCache.contains(key))
        return;
    m_thumbInFlightKey = key;
    const quint64 serial = ++m_thumbSerial;
    const qreal dpr = devicePixelRatioF();
    const QSize box(qMax(1, qRound(kPreviewMaxW * dpr)), qMax(1, qRound(kPreviewMaxH * dpr)));
    const auto series = m_renderSeries;
    const auto cancel = m_cancelFlag;

    auto *watcher = new QFutureWatcher<ThumbRenderResult>(this);
    connect(watcher, &QFutureWatcher<ThumbRenderResult>::finished, this, [this, watcher, serial] {
        const ThumbRenderResult r = watcher->result();
        watcher->deleteLater();
        if (serial != m_thumbSerial)
            return;
        handleThumbResult(r);
    });
    watcher->setFuture(QtConcurrent::run(m_thumbPool,
                                         [series, cancel, key, pages, box, serial]() {
        ThumbRenderResult r;
        r.serial = serial;
        r.key = key;
        r.pages = pages;
        auto cancelled = [&cancel]() { return cancel && cancel->load(std::memory_order_relaxed); };
        if (!series || cancelled())
            return r;
        QVector<QImage> imgs;
        bool anyOk = false;
        for (int pg : pages) {
            if (cancelled())
                return r;
            QSize native;
            QImage img = series->thumbnail(pg, box, &native);
            if (img.isNull()) {
                imgs.append(QImage());
                r.nativeSizes.append(QSize());
            } else {
                anyOk = true;
                imgs.append(img);
                r.nativeSizes.append(native);
            }
        }
        if (anyOk && cancelled())
            return r;
        if (!anyOk) {
            r.failed = true;
            return r;
        }
        QImage composed;
        if (pages.size() == 1) {
            composed = imgs.at(0);
        } else {
            const int gap = qMax(1, qRound(2.0 * double(box.height()) / kPreviewMaxH));
            int totalW = 0;
            int maxH = 1;
            for (const QImage &im : imgs) {
                if (im.isNull())
                    continue;
                totalW += im.width();
                maxH = qMax(maxH, im.height());
            }
            totalW += gap * qMax(0, pages.size() - 1);
            composed = QImage(qMax(1, totalW), maxH, QImage::Format_ARGB32_Premultiplied);
            composed.fill(Qt::transparent);
            QPainter cp(&composed);
            int x = 0;
            for (int i = 0; i < imgs.size(); ++i) {
                if (!imgs.at(i).isNull())
                    cp.drawImage(x, (maxH - imgs.at(i).height()) / 2, imgs.at(i));
                x += (imgs.at(i).isNull() ? 0 : imgs.at(i).width()) + gap;
            }
            cp.end();
            if (composed.width() > box.width() || composed.height() > box.height())
                composed = composed.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        if (composed.isNull())
            r.failed = true;
        else
            r.image = composed;
        return r;
    }));
}

void ReadingWindow::handleThumbResult(const ThumbRenderResult &r)
{
    if (r.key == m_thumbInFlightKey)
        m_thumbInFlightKey = -1;
    if (r.failed) {
        m_thumbFailedKeys.insert(r.key);
    } else if (!r.image.isNull()) {
        for (int i = 0; i < r.pages.size() && i < r.nativeSizes.size(); ++i) {
            if (r.nativeSizes.at(i).isValid() && !r.nativeSizes.at(i).isEmpty())
                m_pageSizes.insert(r.pages.at(i), r.nativeSizes.at(i));
        }
        ThumbEntry e;
        e.base = r.image;
        e.dpr = devicePixelRatioF();
        e.logicalSize = QSizeF(r.image.width() / e.dpr, r.image.height() / e.dpr);
        applyThumbTone(e);
        m_thumbCache.insert(r.key, e);
        m_thumbOrder.removeAll(r.key);
        m_thumbOrder.append(r.key);
        while (m_thumbCache.size() > kThumbCacheLimit && !m_thumbOrder.isEmpty()) {
            const int victim = m_thumbOrder.takeFirst();
            if (victim != r.key)
                m_thumbCache.remove(victim);
        }
    }
    update();
    // 拖动很快时只保留「最新等待目标」：上一张解码完再补最新的，不堆积一串过期请求
    if (thumbPreviewActive() && m_thumbWantedKey >= 0 && m_thumbInFlightKey < 0
            && !m_thumbCache.contains(m_thumbWantedKey) && !m_thumbFailedKeys.contains(m_thumbWantedKey)) {
        submitThumbRender(m_thumbWantedKey, m_thumbWantedPages);
    }
}

bool ReadingWindow::thumbPreviewActive() const
{
    if (!m_isComic || !m_ready || !m_chromeVisible)
        return false;
    if (m_draggingSlider)
        return true;
    return m_thumbHoverActive && m_hoverKind == HitKind::ProgressTrack;
}

void ReadingWindow::ensureThumbPreview(double ratio)
{
    if (!m_isComic || !m_ready)
        return;
    const ComicProgressTarget tg = comicProgressTarget(ratio);
    if (tg.pages.isEmpty())
        return;
    const int key = tg.pages.first();
    m_thumbWantedKey = key;
    m_thumbWantedPages = tg.pages;
    if (m_thumbCache.contains(key) || m_thumbFailedKeys.contains(key))
        return;
    if (m_thumbInFlightKey == key)
        return;
    if (m_thumbInFlightKey < 0)
        submitThumbRender(key, tg.pages);
}

void ReadingWindow::stopThumbPreview()
{
    if (m_thumbHoverTimer)
        m_thumbHoverTimer->stop();
    m_thumbHoverActive = false;
    m_thumbWantedKey = -1;
    m_thumbWantedPages.clear();
}

void ReadingWindow::schedulePreload()
{
    if (!m_ready || !m_isComic)
        return;
    const int pc = m_comic.pageCount();
    m_preloadQueue.clear();
    m_preloadSpreads.clear();
    if (pc <= 0)
        return;
    const int n = m_settings ? qBound(1, m_settings->preloadPages(), 8) : 4;
    if (m_comicMode == ComicMode::Scroll) {
        ensureScrollMetrics();
        const int cur = currentScrollPage();
        const QSize targetW(qMax(1, qRound(m_scrollDisplayW)), 1);
        // 当前可见页立刻前台渲染（paint 里也会请求，这里主动兜底）
        for (int i = cur; i < pc; ++i) {
            const double top = m_scrollTops.value(i, 0.0);
            const double h = m_scrollHeights.value(i, 0.0);
            if (top > m_scrollY + m_stageRect.height() + 2.0)
                break;
            if (top + h < m_scrollY - 2.0)
                continue;
            if (!m_failedPages.contains(i))
                scrollScaledPage(i, QSize(targetW.width(), qMax(1, qRound(h))));
        }
        for (int i = cur + 1; i < qMin(pc, cur + 1 + n); ++i)
            m_preloadQueue.append(i);
        for (int i = cur - 1; i >= qMax(0, cur - 2); --i)
            m_preloadQueue.append(i);
    } else {
        const int cur = canonicalSpreadStart(m_pageIndex);
        ensureSpreadRender(cur, true);
        const int fwd = m_comicMode == ComicMode::Double ? qMax(1, (n + 1) / 2) : n;
        int s = cur;
        for (int i = 0; i < fwd; ++i) {
            const int nxt = nextComicTarget(s);
            if (nxt < 0)
                break;
            s = canonicalSpreadStart(nxt);
            if (s != cur && !m_preloadSpreads.contains(s))
                m_preloadSpreads.append(s);
        }
        const int prev = prevComicTarget(cur);
        if (prev >= 0) {
            const int ps = canonicalSpreadStart(prev);
            if (ps != cur && !m_preloadSpreads.contains(ps))
                m_preloadSpreads.append(ps);
        }
    }
    pumpPreload();
}

void ReadingWindow::ensureSpreadRender(int start, bool foreground)
{
    if (!m_ready || !m_isComic || m_comicMode == ComicMode::Scroll)
        return;
    if (spreadReady(start) || m_pendingSpreadStarts.contains(start))
        return;
    submitPagedRender(start, !foreground);
}

void ReadingWindow::pumpPreload()
{
    if (!m_ready || !m_isComic || m_preloadPending)
        return;
    if (m_comicMode == ComicMode::Scroll) {
        while (!m_preloadQueue.isEmpty()) {
            const int pg = m_preloadQueue.takeFirst();
            const int pc = m_comic.pageCount();
            if (pg < 0 || pg >= pc || m_failedPages.contains(pg))
                continue;
            const QSize target(qMax(1, qRound(m_scrollDisplayW)), qMax(1, qRound(m_scrollHeights.value(pg, 0.0))));
            if (target.height() <= 1)
                continue;
            const qreal dpr = devicePixelRatioF();
            bool cached = false;
            for (const ScaledEntry &e : m_scaledCache) {
                if (e.page == pg && e.target == target && qFuzzyCompare(e.dpr, dpr)
                        && e.epoch == m_renderEpoch) {
                    cached = true;
                    break;
                }
            }
            if (cached || m_pendingScaledKeys.contains(scaledCacheKey(pg, target, dpr)))
                continue;
            submitScaledRender(pg, target, true);
            return;
        }
        return;
    }
    while (!m_preloadSpreads.isEmpty()) {
        const int start = m_preloadSpreads.takeFirst();
        if (spreadReady(start) || m_pendingSpreadStarts.contains(start))
            continue;
        submitPagedRender(start, true);
        return;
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
    if (m_waitHintTimer)
        m_waitHintTimer->stop();
    syncLoadingSpinner(false);
    m_showWaitHint = false;
    beginModeGhost();
    if (m_comicMode == ComicMode::Scroll)
        m_pageIndex = currentScrollPage();

    stopFlipAnimation();
    stopSmoothScroll();
    m_comicMode = mode;
    m_zoom = 1.0;
    m_pan = QPointF();
    m_scrollPanX = 0.0;
    m_scrollY = 0.0;
    m_wheelAccum = 0;
    m_wheelPixelAccum = 0;
    m_scrollMetricsDirty = true;
    clearThumbCache();          // 单页 / 双页 / 卷轴的目标页组合不同，缩略图需重新取
    invalidateScaledCache();
    m_preloadQueue.clear();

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
                qWarning().noquote() << L10n::ui(QStringLiteral("阅读窗口：保存每本漫画的阅读模式失败：%1")).arg(err);
        }
    }
    clampPan();
    rebuildHits();
    markProgressDirty();
    update();
    schedulePreload();
    restartAutoTimer();
}

void ReadingWindow::setComicPageGap(int gap)
{
    if (!m_isComic || !m_ready)
        return;
    gap = qBound(AppSettings::kMinComicPageGap, gap, AppSettings::kMaxComicPageGap);
    if (gap == m_pageGap)
        return;
    m_pageGap = gap;
    if (m_settings)
        m_settings->setComicPageGap(gap);
    if (m_settingSliderDragging) {
        // 拖动期间只更新数值与滑条；旧帧原位保留，停顿 90ms / 松手后再提交重渲染，不闪屏
        m_geometryDirtyWhileDrag = true;
        if (m_settingCommitTimer) {
            m_settingCommitTimer->stop();
            m_settingCommitTimer->start();
        }
        update();
        return;
    }
    const int curPage = (m_comicMode == ComicMode::Scroll) ? currentScrollPage() : m_pageIndex;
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

void ReadingWindow::stepComicPageGap(int direction)
{
    if (!m_isComic || !m_ready)
        return;
    int nearest = 0;
    int best = 1 << 30;
    for (int i = 0; i < 4; ++i) {
        const int d = qAbs(kGapPresets[i] - m_pageGap);
        if (d < best) {
            best = d;
            nearest = i;
        }
    }
    const int next = qBound(0, nearest + direction, 3);
    setComicPageGap(kGapPresets[next]);
}

void ReadingWindow::setReadingBrightness(int percent)
{
    const int v = qBound(AppSettings::kMinReadingBrightness, percent, AppSettings::kMaxReadingBrightness);
    if (v == m_readingBrightness)
        return;
    m_readingBrightness = v;
    if (m_settings)
        m_settings->setReadingBrightness(v);
    if (!m_isComic && m_ready) {
        m_docDirty = true;
        ensureNovelDoc();
    }
    // 漫画单页 / 双页 / 卷轴：底图不重渲染，绘制时按当前参数即时重调色，拖动滑条实时反馈且不闪屏
    update();
}

void ReadingWindow::setReadingContrast(int percent)
{
    const int v = qBound(AppSettings::kMinReadingContrast, percent, AppSettings::kMaxReadingContrast);
    if (v == m_readingContrast)
        return;
    m_readingContrast = v;
    if (m_settings)
        m_settings->setReadingContrast(v);
    if (!m_isComic && m_ready) {
        m_docDirty = true;
        ensureNovelDoc();
    }
    update();
}

void ReadingWindow::setStageBg(const QColor &color)
{
    if (!color.isValid() || color.name() == m_stageBgColor.name())
        return;
    m_stageBgColor = color;
    if (m_settings)
        m_settings->setReadingStageBg(color);
    update();
}

bool ReadingWindow::isAdPage(int page) const
{
    return m_adPages.contains(page);
}

bool ReadingWindow::currentSpreadIsAd() const
{
    if (!m_isComic || !m_ready)
        return false;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return false;
    const int cur = qBound(0, m_pageIndex, pc - 1);
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(cur);
        if (sp.second >= 0)
            return m_adPages.contains(sp.first) && m_adPages.contains(sp.second);
        return m_adPages.contains(sp.first);
    }
    return m_adPages.contains(cur);
}

void ReadingWindow::toggleAdPage()
{
    if (!m_isComic || !m_ready || m_bookId <= 0)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    const int cur = m_comicMode == ComicMode::Scroll ? currentScrollPage()
                                                     : qBound(0, m_pageIndex, pc - 1);
    QVector<int> pages;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(cur);
        pages.append(sp.first);
        if (sp.second >= 0)
            pages.append(sp.second);
    } else {
        pages.append(cur);
    }
    bool allMarked = true;
    for (int p : pages) {
        if (!m_adPages.contains(p)) {
            allMarked = false;
            break;
        }
    }
    const bool wantAd = !allMarked;
    bool changed = false;
    if (m_database && m_database->isOpen()) {
        ReadingDao dao(*m_database);
        QString err;
        for (int p : pages) {
            if (dao.setAdPage(m_bookId, p, wantAd, &err)) {
                if (wantAd)
                    m_adPages.insert(p);
                else
                    m_adPages.remove(p);
                changed = true;
            } else if (!err.isEmpty()) {
                qWarning().noquote() << L10n::ui(QStringLiteral("阅读窗口：保存广告页标记失败：%1")).arg(err);
            }
        }
    } else {
        for (int p : pages) {
            if (wantAd)
                m_adPages.insert(p);
            else
                m_adPages.remove(p);
        }
        changed = true;
    }
    if (!changed)
        return;
    rebuildHits();
    if (!m_chromeVisible)
        showChrome();
    else
        update();
}

void ReadingWindow::jumpToEpisode(int episode)
{
    if (!m_isComic || !m_ready || episode < 0 || episode >= m_comic.episodeCount())
        return;
    setComicPage(m_comic.firstPageOfEpisode(episode), true);
    restartAutoTimer();
}

QRectF ReadingWindow::episodeListRect() const
{
    if (m_episodeRect.isEmpty())
        return QRectF();
    return QRectF(m_episodeRect.left(), m_episodeRect.top() + kEpisodeHeaderH,
                  m_episodeRect.width(), qMax(0.0, m_episodeRect.height() - kEpisodeHeaderH));
}

int ReadingWindow::episodeMaxScroll() const
{
    if (m_episodeRect.isEmpty())
        return 0;
    const int n = m_comic.episodeCount();
    if (n <= 6)
        return 0;
    const QRectF list = episodeListRect();
    return qMax(0, int(std::ceil(6.0 + n * kEpisodeRowH + 8.0 - list.height())));
}

void ReadingWindow::scrollEpisodeBy(int delta)
{
    const int next = qBound(0, m_episodeScroll + delta, episodeMaxScroll());
    if (next == m_episodeScroll)
        return;
    m_episodeScroll = next;
    rebuildHits();
    update();
}

int ReadingWindow::nextComicTarget(int from) const
{
    if (!m_isComic || m_comic.pageCount() <= 0)
        return -1;
    const int pc = m_comic.pageCount();
    from = qBound(0, from, pc - 1);
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(from);
        const int ep = m_comic.episodeOfPage(sp.first);
        if (ep < 0)
            return -1;
        const int start = m_comic.firstPageOfEpisode(ep);
        const int count = qMax(1, m_comic.episodePageCount(ep));
        const int local = sp.first - start;
        const int nextLocal = ReaderMath::nextSpreadStart(local, count, true);
        if (nextLocal != local)
            return start + nextLocal;
        if (ep + 1 < m_comic.episodeCount())
            return m_comic.firstPageOfEpisode(ep + 1);
        return -1;
    }
    if (m_comicMode == ComicMode::Single)
        return from + 1 < pc ? from + 1 : -1;
    return -1;
}

int ReadingWindow::prevComicTarget(int from) const
{
    if (!m_isComic || m_comic.pageCount() <= 0)
        return -1;
    const int pc = m_comic.pageCount();
    from = qBound(0, from, pc - 1);
    if (m_comicMode == ComicMode::Double) {
        const auto sp = comicSpread(from);
        const int ep = m_comic.episodeOfPage(sp.first);
        if (ep < 0)
            return -1;
        const int start = m_comic.firstPageOfEpisode(ep);
        const int count = qMax(1, m_comic.episodePageCount(ep));
        const int local = sp.first - start;
        const int prevLocal = ReaderMath::prevSpreadStart(local, count, true);
        if (prevLocal != local)
            return start + prevLocal;
        if (ep > 0) {
            const int prevEp = ep - 1;
            const int pStart = m_comic.firstPageOfEpisode(prevEp);
            const int pCount = qMax(1, m_comic.episodePageCount(prevEp));
            const auto psp = ReaderMath::spreadForPage(pCount - 1, pCount, true);
            return pStart + psp.first;
        }
        return -1;
    }
    if (m_comicMode == ComicMode::Single)
        return from > 0 ? from - 1 : -1;
    return -1;
}

void ReadingWindow::setComicPage(int pageIndex, bool resetPan, int flipDir)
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
    const int oldStart = canonicalSpreadStart(m_pageIndex);
    const int newStart = m_comicMode == ComicMode::Double ? comicSpread(pageIndex).first : pageIndex;
    // 单页 / 双页切页时回到原比例（100%）：放大只用于看当前页，翻到下一页恢复整页适配。
    // 先按旧页固定过渡底图，再切换页号，避免把旧缩放的预载帧误当成新目标。
    if (m_comicMode != ComicMode::Scroll && newStart != oldStart
            && std::abs(m_zoom - 1.0) > 0.001) {
        m_zoom = 1.0;
        m_pan = QPointF();
        invalidateScaledCache();
    }
    m_pageIndex = newStart;
    if (m_comicMode == ComicMode::Scroll) {
        stopFlipAnimation();
        if (m_waitHintTimer)
            m_waitHintTimer->stop();
        m_showWaitHint = false;
        centerScrollOnPage(pageIndex);
    } else {
        // 单页 / 双页：相邻页 / 跨页大跳都做原位交叉淡入（不位移不缩放）；目标没渲染好时先保留旧页，由后台完成后再过渡
        showCurrentPagedSpread(flipDir);
    }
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
    noteReadingNavigation();
    if (m_comicMode == ComicMode::Scroll) {
        scrollComicBy(m_stageRect.height() * 0.86);
        return;
    }
    const int cur = m_comicMode == ComicMode::Double ? comicSpread(m_pageIndex).first : m_pageIndex;
    int target = nextComicTarget(cur);
    int guard = 0;
    while (target >= 0 && isAdPage(target) && guard++ < pc)
        target = nextComicTarget(target);
    if (target >= 0)
        setComicPage(target, true, 1);
    restartAutoTimer();
}

void ReadingWindow::prevComicStep()
{
    if (!m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0)
        return;
    noteReadingNavigation();
    if (m_comicMode == ComicMode::Scroll) {
        scrollComicBy(-m_stageRect.height() * 0.86);
        return;
    }
    const int cur = m_comicMode == ComicMode::Double ? comicSpread(m_pageIndex).first : m_pageIndex;
    int target = prevComicTarget(cur);
    int guard = 0;
    while (target >= 0 && isAdPage(target) && guard++ < pc)
        target = prevComicTarget(target);
    if (target >= 0)
        setComicPage(target, true, -1);
    restartAutoTimer();
}

void ReadingWindow::scrollComicBy(double delta)
{
    if (!m_isComic || m_comicMode != ComicMode::Scroll || delta == 0.0)
        return;
    noteReadingNavigation();
    ensureScrollMetrics();
    const double maxY = qMax(0.0, m_scrollTotalH - m_stageRect.height());
    const double base = m_smoothScrollActive ? m_smoothScrollTarget : m_scrollY;
    const double target = qBound(0.0, base + delta, maxY);
    smoothScrollTo(target);
    restartAutoTimer();
}

void ReadingWindow::smoothScrollTo(double target)
{
    double maxY = 0.0;
    if (m_isComic) {
        if (m_comicMode != ComicMode::Scroll)
            return;
        ensureScrollMetrics();
        maxY = qMax(0.0, m_scrollTotalH - m_stageRect.height());
    } else {
        if (!m_novel.isOpen())
            return;
        ensureNovelDoc();
        maxY = m_docMaxScroll;
    }
    m_smoothScrollTarget = qBound(0.0, target, maxY);
    if (qAbs(m_smoothScrollTarget - m_scrollY) < 0.35) {
        m_scrollY = m_smoothScrollTarget;
        stopSmoothScroll();
        if (m_isComic) {
            const int pg = currentScrollPage();
            if (pg != m_pageIndex) {
                m_pageIndex = pg;
                schedulePreload();
            }
        }
        markProgressDirty();
        update();
        return;
    }
    m_smoothScrollActive = true;
    if (m_scrollTimer && !m_scrollTimer->isActive())
        m_scrollTimer->start();
    update();
}

void ReadingWindow::stopSmoothScroll()
{
    if (m_scrollTimer)
        m_scrollTimer->stop();
    m_smoothScrollActive = false;
    m_smoothScrollTarget = m_scrollY;
}

void ReadingWindow::tickSmoothScroll()
{
    if (!m_smoothScrollActive) {
        if (m_scrollTimer)
            m_scrollTimer->stop();
        return;
    }
    if (m_isComic && m_comicMode != ComicMode::Scroll) {
        stopSmoothScroll();
        return;
    }
    if (!m_isComic && !m_novel.isOpen()) {
        stopSmoothScroll();
        return;
    }
    const double diff = m_smoothScrollTarget - m_scrollY;
    if (qAbs(diff) < 0.75) {
        m_scrollY = m_smoothScrollTarget;
        m_smoothScrollActive = false;
        if (m_scrollTimer)
            m_scrollTimer->stop();
    } else {
        // 指数缓动：离目标越远走得越快，临近目标自然收住
        m_scrollY += diff * 0.30;
    }
    if (m_isComic) {
        m_scrollY = qBound(0.0, m_scrollY, qMax(0.0, m_scrollTotalH - m_stageRect.height()));
        const int pg = currentScrollPage();
        if (pg != m_pageIndex) {
            m_pageIndex = pg;
            schedulePreload();
        }
    } else {
        m_scrollY = qBound(0.0, m_scrollY, m_docMaxScroll);
    }
    markProgressDirty();
    update();
}

void ReadingWindow::setComicZoom(double zoom)
{
    if (!m_isComic || !m_ready)
        return;
    const double z = qBound(kMinZoom, zoom, kMaxZoom);
    if (qFuzzyCompare(z, m_zoom))
        return;
    stopSmoothScroll();
    if (m_settingSliderDragging) {
        // 拖动缩放滑条：以舞台中心为锚点（pan 随缩放同比变化），只改数值，画面用旧底图按比例即时预览；
        // 停顿 / 松手后出清晰重渲染
        const double factor = z / qMax(0.001, m_zoom);
        m_zoom = z;
        if (m_comicMode != ComicMode::Scroll) {
            m_pan *= factor;
            clampPan();
        }
        m_geometryDirtyWhileDrag = true;
        if (m_settingCommitTimer) {
            m_settingCommitTimer->stop();
            m_settingCommitTimer->start();
        }
        update();
        return;
    }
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
        const double factor = z / qMax(0.001, m_zoom);
        m_zoom = z;
        m_pan *= factor;
        clampPan();
    }
    invalidateScaledCache();
    rebuildHits();
    update();
    schedulePreload();
}

void ReadingWindow::setComicZoomAt(double zoom, const QPointF &anchorPos)
{
    if (!m_isComic || !m_ready)
        return;
    const double z = qBound(kMinZoom, zoom, kMaxZoom);
    if (qFuzzyCompare(z, m_zoom))
        return;
    QPointF anchor = anchorPos;
    if (!m_stageRect.contains(anchor))
        anchor = m_stageRect.center();
    stopSmoothScroll();
    if (m_settingSliderDragging) {
        setComicZoom(z);
        return;
    }
    if (m_comicMode == ComicMode::Scroll) {
        ensureScrollMetrics();
        const double oldW = qMax(1.0, m_scrollDisplayW);
        const double anchorLocalY = anchor.y() - m_stageRect.top();
        const double oldContentY = m_scrollY + anchorLocalY;
        const double anchorLocalX = anchor.x() - m_stageRect.left();
        const double oldContentX = anchorLocalX - (m_stageRect.width() - oldW) / 2.0 + m_scrollPanX;
        const double relX = oldContentX / oldW;
        const int pc = m_comic.pageCount();
        int pg = qBound(0, m_pageIndex, qMax(0, pc - 1));
        double relY = 0.0;
        const double probe = qBound(0.0, oldContentY, qMax(0.0, m_scrollTotalH - 0.001));
        for (int i = 0; i < pc; ++i) {
            const double top = m_scrollTops.value(i, 0.0);
            const double h = qMax(1.0, m_scrollHeights.value(i, 0.0));
            if (probe < top + h || i == pc - 1) {
                pg = i;
                relY = qBound(0.0, (probe - top) / h, 1.0);
                break;
            }
        }
        m_zoom = z;
        m_scrollMetricsDirty = true;
        ensureScrollMetrics();
        const double newW = qMax(1.0, m_scrollDisplayW);
        const double maxY = qMax(0.0, m_scrollTotalH - m_stageRect.height());
        const double newAnchorY = m_scrollTops.value(pg, 0.0) + relY * m_scrollHeights.value(pg, 0.0);
        m_scrollY = qBound(0.0, newAnchorY - anchorLocalY, maxY);
        const double newPanX = (m_stageRect.width() - newW) / 2.0 + relX * newW - anchorLocalX;
        m_scrollPanX = qBound(0.0, newPanX, qMax(0.0, newW - m_stageRect.width()));
        m_pageIndex = currentScrollPage();
    } else {
        // 以鼠标所在画面点为锚：缩放前后该点下的漫画内容保持不动，超出边界时再夹回可平移范围
        const double factor = z / qMax(0.001, m_zoom);
        const double dx = anchor.x() - m_stageRect.center().x();
        const double dy = anchor.y() - m_stageRect.center().y();
        const QPointF newPan(m_pan.x() * factor + dx * (1.0 - factor),
                             m_pan.y() * factor + dy * (1.0 - factor));
        m_zoom = z;
        m_pan = newPan;
        clampPan();
    }
    invalidateScaledCache();
    rebuildHits();
    update();
    schedulePreload();
}

void ReadingWindow::commitGeometrySetting(bool immediate)
{
    if (m_settingCommitTimer)
        m_settingCommitTimer->stop();
    if (!m_isComic || !m_ready) {
        m_geometryDirtyWhileDrag = false;
        return;
    }
    if (!m_geometryDirtyWhileDrag) {
        if (immediate)
            update();
        return;
    }
    m_geometryDirtyWhileDrag = false;
    if (m_comicMode == ComicMode::Scroll) {
        const double oldMax = qMax(1.0, m_scrollTotalH - m_stageRect.height());
        const double frac = qBound(0.0, m_scrollY / oldMax, 1.0);
        m_scrollMetricsDirty = true;
        invalidateScaledCache();
        ensureScrollMetrics();
        const double newMax = qMax(0.0, m_scrollTotalH - m_stageRect.height());
        m_scrollY = qBound(0.0, frac * newMax, newMax);
        m_pageIndex = currentScrollPage();
    } else {
        clampPan();
        invalidateScaledCache();
    }
    rebuildHits();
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
    if (m_smoothScrollActive)
        m_smoothScrollTarget = qBound(0.0, m_smoothScrollTarget, maxY);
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
    stopSmoothScroll();
    m_scrollY = m_scrollTops.value(page, 0.0);
    clampScroll();
    if (m_smoothScrollActive)
        m_smoothScrollTarget = m_scrollY;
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
    stopSmoothScroll();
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
        addBlock(bf, cf, L10n::ui(QStringLiteral("· 全 书 完 ·")));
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
    m_smoothScrollTarget = m_scrollY;
    m_smoothScrollActive = false;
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
               Qt::AlignVCenter | Qt::AlignLeft, L10n::ui(QStringLiteral("目录")));
    p.setFont(uiFont(11));
    p.setPen(pal.barMuted);
    p.drawText(QRectF(dr.left() + 22.0, dr.top(), dr.width() - 44.0, kTocHeaderH),
               Qt::AlignVCenter | Qt::AlignRight,
               L10n::ui(QStringLiteral("共 %1 章")).arg(m_novel.chapterCount()));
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
    stopSmoothScroll();
    m_chapter = chapter;
    m_docDirty = true;
    rebuildNovelDoc(false);
    m_scrollY = qBound(0.0, qBound(0.0, fraction, 1.0) * m_docMaxScroll, m_docMaxScroll);
    m_smoothScrollTarget = m_scrollY;
    m_smoothScrollActive = false;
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
    noteReadingNavigation();
    ensureNovelDoc();
    const double base = m_smoothScrollActive ? m_smoothScrollTarget : m_scrollY;
    double target = base + delta;
    if (delta > 0.0 && target > m_docMaxScroll + 0.5) {
        if (m_chapter + 1 < m_novel.chapterCount()) {
            setNovelChapter(m_chapter + 1, 0.0, true);
            restartAutoTimer();
            return;
        }
        target = m_docMaxScroll;
    } else if (delta < 0.0 && target < -0.5) {
        if (m_chapter > 0) {
            setNovelChapter(m_chapter - 1, 1.0, true);
            restartAutoTimer();
            return;
        }
        target = 0.0;
    }
    smoothScrollTo(qBound(0.0, target, m_docMaxScroll));
    restartAutoTimer();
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
        // 进度条只表示当前这一集的页进度（整条轨道对应当前集页数）
        return comicProgressBarRatioForCurrent();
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
        qWarning().noquote() << L10n::ui(QStringLiteral("阅读窗口：保存阅读进度失败：%1")).arg(err);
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
                    ? L10n::ui(QStringLiteral("第 %1 集 · 第 %2 页")).arg(ep + 1).arg(local + 1)
                    : (pc > 0 ? L10n::ui(QStringLiteral("第 %1 页")).arg(local + 1) : L10n::ui(QStringLiteral("漫画")));
        } else {
            e.detail = pc > 0 ? L10n::ui(QStringLiteral("第 %1 页")).arg(page + 1) : L10n::ui(QStringLiteral("漫画"));
        }
        e.percent = ReaderMath::comicPercent(page, pc);
    } else {
        QString t = m_novel.chapterTitle(m_chapter);
        if (t.size() > 16)
            t = t.left(15) + QStringLiteral("…");
        e.detail = L10n::ui(QStringLiteral("第 %1 章 · %2")).arg(m_chapter + 1).arg(t);
        e.percent = ReaderMath::novelPercent(m_chapter, m_novel.chapterCount(), novelFraction());
    }
    ReadingDao dao(*m_database);
    QString err;
    dao.addHistory(e, &err);
    if (!err.isEmpty()) {
        qWarning().noquote() << L10n::ui(QStringLiteral("阅读窗口：写入阅读历史失败：%1")).arg(err);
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
        const ComicProgressTarget tg = comicProgressTarget(ratio);
        if (tg.pages.isEmpty())
            return;
        const int target = qBound(0, tg.pages.first(), pc - 1);
        if (m_comicMode == ComicMode::Scroll) {
            ensureScrollMetrics();
            centerScrollOnPage(target);
            markProgressDirty();
            update();
            schedulePreload();
        } else {
            const int current = m_comicMode == ComicMode::Double ? comicSpread(m_pageIndex).first : m_pageIndex;
            const int dir = target > current ? 1 : (target < current ? -1 : 0);
            setComicPage(target, true, dir);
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

void ReadingWindow::applySettingSliderFromX(int sliderId, double x)
{
    const Hit *hit = nullptr;
    for (const Hit &h : m_hits) {
        if (h.kind == HitKind::Slider && h.arg == sliderId) {
            hit = &h;
            break;
        }
    }
    if (!hit || hit->rect.width() <= 1.0)
        return;
    const double left = hit->rect.left() + 8.0;
    const double w = qMax(1.0, hit->rect.width() - 16.0);
    const double ratio = qBound(0.0, (x - left) / w, 1.0);
    switch (static_cast<SettingSlider>(sliderId)) {
    case SettingSlider::Zoom: {
        const double z = kMinZoom + ratio * (kMaxZoom - kMinZoom);
        double rounded = qRound(z * 100.0) / 100.0;
        if (std::abs(rounded - 1.0) < 0.015)
            rounded = 1.0;
        setComicZoom(rounded);
        break;
    }
    case SettingSlider::PageGap: {
        const int v = AppSettings::kMinComicPageGap
                + qRound(ratio * (AppSettings::kMaxComicPageGap - AppSettings::kMinComicPageGap));
        setComicPageGap(v);
        break;
    }
    case SettingSlider::Brightness: {
        const int v = AppSettings::kMinReadingBrightness
                + qRound(ratio * (AppSettings::kMaxReadingBrightness - AppSettings::kMinReadingBrightness));
        setReadingBrightness(v);
        break;
    }
    case SettingSlider::Contrast: {
        const int v = AppSettings::kMinReadingContrast
                + qRound(ratio * (AppSettings::kMaxReadingContrast - AppSettings::kMinReadingContrast));
        setReadingContrast(v);
        break;
    }
    case SettingSlider::FontSize: {
        const int v = AppSettings::kMinNovelFontSize
                + qRound(ratio * (AppSettings::kMaxNovelFontSize - AppSettings::kMinNovelFontSize));
        setNovelFont(v);
        break;
    }
    case SettingSlider::LineHeight: {
        double v = AppSettings::kMinLineHeight
                + ratio * (AppSettings::kMaxLineHeight - AppSettings::kMinLineHeight);
        v = qRound(v / 0.05) * 0.05;
        setNovelLineHeight(v);
        break;
    }
    }
}

void ReadingWindow::setHover(HitKind kind, int arg)
{
    const HitKind oldKind = m_hoverKind;
    if (oldKind == kind && m_hoverArg == arg)
        return;
    if (oldKind == HitKind::ProgressTrack && kind != HitKind::ProgressTrack)
        stopThumbPreview();
    m_hoverKind = kind;
    m_hoverArg = arg;
    if (m_isComic && kind == HitKind::ProgressTrack && oldKind != HitKind::ProgressTrack
            && !m_draggingSlider && m_ready && m_chromeVisible && m_thumbHoverTimer
            && !m_thumbHoverTimer->isActive()) {
        // 鼠标先在进度条上停一小会儿再弹缩略图，快速扫过时不用每页都解码
        m_thumbHoverTimer->start();
    }
    update();
}

// =====================================================================
// 浮层：显示 / 隐藏 / 设置面板 / 目录
// =====================================================================

bool ReadingWindow::inChromeHotZone(const QPointF &pos) const
{
    if (m_stageRect.isEmpty())
        return false;
    // 浮层收起时，只有鼠标真正贴到窗口顶 / 底边缘（ComicRack 底部导航、沉浸式阅读器的边缘唤出）才显示浮层，
    // 不再在画面上下各一大片区域里一划过就弹出来。
    return pos.y() <= m_cardRect.top() + kChromeHotZoneH
            || pos.y() >= m_cardRect.bottom() - kChromeHotZoneH;
}

void ReadingWindow::noteReadingNavigation()
{
    if (!m_chromeVisible || m_settingsOpen || m_episodeMenuOpen || m_tocOpen || m_jumpOpen || m_draggingSlider)
        return;
    scheduleChromeHide(kChromeLeaveMs);
}

void ReadingWindow::showChrome()
{
    if (!m_ready || m_tocOpen || m_slackMode || m_jumpOpen)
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
    if (!m_ready || !m_chromeVisible || m_settingsOpen || m_tocOpen || m_episodeMenuOpen || m_jumpOpen
            || m_draggingSlider || m_stagePanning)
        return;
    stopThumbPreview();
    m_chromeVisible = false;
    // 记录指针此刻是否仍在边缘热区：若在，必须先把鼠标移出热区再回来才会重新弹出
    m_chromeHotEdge = inChromeHotZone(m_mousePos);
    m_hoverKind = HitKind::None;
    m_hoverArg = -1;
    m_pressedKind = HitKind::None;
    m_pressedArg = -1;
    m_draggingSlider = false;
    rebuildHits();
    update();
}

void ReadingWindow::scheduleChromeHide(int delayMs)
{
    if (!m_chromeTimer)
        return;
    if (m_settingsOpen || m_episodeMenuOpen || m_jumpOpen) {
        m_chromeTimer->stop();
        return;
    }
    m_chromeTimer->start(delayMs > 0 ? delayMs : kChromeHideMs);
}

void ReadingWindow::toggleChrome()
{
    if (!m_ready || m_tocOpen || m_slackMode || m_jumpOpen)
        return;
    if (m_chromeVisible) {
        stopThumbPreview();
        m_settingsOpen = false;
        m_episodeMenuOpen = false;
        m_episodeScroll = 0;
        m_chromeVisible = false;
        if (m_chromeTimer)
            m_chromeTimer->stop();
        m_chromeHotEdge = inChromeHotZone(m_mousePos);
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
        m_episodeMenuOpen = false;
        m_episodeScroll = 0;
        m_chromeVisible = true;
        if (m_chromeTimer)
            m_chromeTimer->stop();
    } else {
        scheduleChromeHide();
    }
    rebuildHits();
    update();
}

void ReadingWindow::toggleEpisodeMenu()
{
    if (!m_isComic || !m_ready || m_comic.episodeCount() <= 1)
        return;
    m_episodeMenuOpen = !m_episodeMenuOpen;
    if (m_episodeMenuOpen) {
        m_settingsOpen = false;
        m_chromeVisible = true;
        if (m_chromeTimer)
            m_chromeTimer->stop();
        const int curEp = qMax(0, m_comic.episodeOfPage(m_pageIndex));
        if (curEp >= 6) {
            const double rowTop = 6.0 + curEp * kEpisodeRowH;
            m_episodeScroll = qMax(0, int(std::ceil(rowTop - 2.0 * kEpisodeRowH)));
        } else {
            m_episodeScroll = 0;
        }
        // 先按当前目标集滚动到可见范围，再收一次上限（矩形还没算出来时用可见行数估算）
        if (m_comic.episodeCount() > 6) {
            const int visible = 6;
            const double listH = 8.0 + visible * kEpisodeRowH;
            const int maxS = qMax(0, int(std::ceil(6.0 + m_comic.episodeCount() * kEpisodeRowH + 8.0 - listH)));
            const double rowTop2 = 6.0 + curEp * kEpisodeRowH;
            if (rowTop2 < m_episodeScroll + 6.0)
                m_episodeScroll = int(rowTop2 - 6.0);
            else if (rowTop2 + kEpisodeRowH > m_episodeScroll + listH - 6.0)
                m_episodeScroll = int(std::ceil(rowTop2 + kEpisodeRowH - listH + 6.0));
            m_episodeScroll = qBound(0, m_episodeScroll, maxS);
        }
    } else {
        m_episodeScroll = 0;
        scheduleChromeHide();
    }
    rebuildHits();
    update();
}

void ReadingWindow::closeEpisodeMenu()
{
    if (!m_episodeMenuOpen)
        return;
    m_episodeMenuOpen = false;
    m_episodeScroll = 0;
    m_hoverKind = HitKind::None;
    m_hoverArg = -1;
    rebuildHits();
    scheduleChromeHide();
    update();
}

void ReadingWindow::toggleSlackMode()
{
    if (!m_ready)
        return;
    m_slackMode = !m_slackMode;
    if (m_slackMode) {
        stopFlipAnimation();
        stopSmoothScroll();
        m_settingsOpen = false;
        m_episodeMenuOpen = false;
        m_episodeScroll = 0;
        m_tocOpen = false;
        m_jumpOpen = false;
        m_jumpBuffer.clear();
        m_chromeVisible = false;
        m_hoverKind = HitKind::None;
        m_hoverArg = -1;
        m_pressedKind = HitKind::None;
        m_pressedArg = -1;
        m_draggingSlider = false;
        if (m_chromeTimer)
            m_chromeTimer->stop();
        setWindowTitle(L10n::ui(QStringLiteral("季度工作总结.docx - Word")));
    } else {
        setWindowTitle(L10n::ui(QStringLiteral("《%1》 · 墨卷阅读")).arg(m_book.title));
    }
    restartAutoTimer();
    rebuildHits();
    update();
}

void ReadingWindow::openJumpOverlay()
{
    if (!m_isComic || !m_ready || m_comic.pageCount() <= 0)
        return;
    m_jumpOpen = true;
    m_jumpBuffer.clear();
    m_settingsOpen = false;
    m_episodeMenuOpen = false;
    m_episodeScroll = 0;
    if (m_chromeTimer)
        m_chromeTimer->stop();
    rebuildHits();
    update();
}

void ReadingWindow::closeJumpOverlay()
{
    if (!m_jumpOpen)
        return;
    m_jumpOpen = false;
    m_jumpBuffer.clear();
    rebuildHits();
    update();
}

void ReadingWindow::commitJump()
{
    if (!m_jumpOpen || !m_isComic || !m_ready)
        return;
    const int pc = m_comic.pageCount();
    if (pc <= 0) {
        closeJumpOverlay();
        return;
    }
    const int cur = qBound(0, m_pageIndex, pc - 1);
    const int ep = m_comic.episodeOfPage(cur);
    const int start = ep >= 0 ? m_comic.firstPageOfEpisode(ep) : 0;
    const int count = ep >= 0 ? qMax(1, m_comic.episodePageCount(ep)) : qMax(1, pc);
    bool ok = false;
    const int num = m_jumpBuffer.toInt(&ok);
    if (!ok || num < 1 || num > count) {
        m_jumpBuffer.clear();     // 页码不合法：清空重输，不关闭弹层
        update();
        return;
    }
    const int target = start + num - 1;
    const int current = m_comicMode == ComicMode::Double ? comicSpread(m_pageIndex).first : m_pageIndex;
    const int dir = target > current ? 1 : (target < current ? -1 : 0);
    m_jumpOpen = false;
    m_jumpBuffer.clear();
    setComicPage(target, true, dir);
    rebuildHits();
    update();
    restartAutoTimer();
}

void ReadingWindow::restartAutoTimer()
{
    if (!m_autoTimer)
        return;
    if (!m_ready || m_autoTurnSec <= 0 || m_slackMode || m_tocOpen) {
        m_autoTimer->stop();
        return;
    }
    m_autoTimer->start(m_autoTurnSec * 1000);
}

void ReadingWindow::setAutoTurnSeconds(int seconds)
{
    const int normalized = (seconds == 3 || seconds == 5 || seconds == 10) ? seconds : 0;
    if (normalized == m_autoTurnSec)
        return;
    m_autoTurnSec = normalized;
    if (m_settings)
        m_settings->setAutoTurnSeconds(normalized);
    restartAutoTimer();
    update();
}

void ReadingWindow::closeToc()
{
    if (!m_tocOpen)
        return;
    m_tocOpen = false;
    m_tocScroll = 0;
    rebuildHits();
    restartAutoTimer();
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
    case HitKind::EpisodeMenu:
        toggleEpisodeMenu();
        break;
    case HitKind::EpisodeRow:
        jumpToEpisode(hit.arg);
        closeEpisodeMenu();
        break;
    case HitKind::SlackMode:
        toggleSlackMode();
        break;
    case HitKind::AutoTurn:
        setAutoTurnSeconds(hit.arg);
        break;
    case HitKind::BgColor: {
        const int idx = qBound(0, hit.arg, 3);
        setStageBg(QColor(kStageBgPresets[idx]));
        break;
    }
    case HitKind::MarkAd:
        toggleAdPage();
        break;
    case HitKind::Toc:
        if (!m_isComic) {
            if (m_tocOpen) {
                closeToc();
            } else {
                m_tocOpen = true;
                m_settingsOpen = false;
                m_episodeMenuOpen = false;
                m_chromeVisible = false;
                if (m_chromeTimer)
                    m_chromeTimer->stop();
                scrollTocToChapter();
                rebuildHits();
                restartAutoTimer();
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
    case HitKind::ThemePaper:
        setNovelTheme(NovelTheme::Paper, true);
        break;
    case HitKind::ThemeSepia:
        setNovelTheme(NovelTheme::Sepia, true);
        break;
    case HitKind::ThemeNight:
        setNovelTheme(NovelTheme::Night, true);
        break;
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
    if (m_ready && m_isComic)
        schedulePreload();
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
        if (m_ready && m_isComic)
            schedulePreload();
    }
}

void ReadingWindow::closeEvent(QCloseEvent *event)
{
    if (m_saveTimer)
        m_saveTimer->stop();
    if (m_tickTimer)
        m_tickTimer->stop();
    if (m_autoTimer)
        m_autoTimer->stop();
    if (m_clockTimer)
        m_clockTimer->stop();
    if (m_flipTimer)
        m_flipTimer->stop();
    if (m_scrollTimer)
        m_scrollTimer->stop();
    if (m_modeGhostTimer)
        m_modeGhostTimer->stop();
    if (m_waitHintTimer)
        m_waitHintTimer->stop();
    if (m_spinTimer)
        m_spinTimer->stop();
    stopThumbPreview();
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
    if (m_slackMode) {
        if (key == Qt::Key_Escape || key == Qt::Key_QuoteLeft || key == Qt::Key_AsciiTilde
                || (key == Qt::Key_M && (event->modifiers() & Qt::ControlModifier)))
            toggleSlackMode();
        event->accept();
        return;
    }
    if (m_jumpOpen) {
        if (key == Qt::Key_Escape) {
            closeJumpOverlay();
        } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            commitJump();
        } else if (key == Qt::Key_Backspace) {
            if (!m_jumpBuffer.isEmpty()) {
                m_jumpBuffer.chop(1);
                update();
            }
        } else {
            const QString t = event->text();
            if (t.size() == 1 && t.at(0).isDigit() && m_jumpBuffer.size() < 4) {
                m_jumpBuffer.append(t.at(0));
                update();
            }
        }
        event->accept();
        return;
    }
    if (key == Qt::Key_Escape) {
        if (m_ready && m_settingsOpen) {
            toggleSettings();
        } else if (m_ready && m_episodeMenuOpen) {
            closeEpisodeMenu();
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
    if (key == Qt::Key_QuoteLeft || key == Qt::Key_AsciiTilde) {
        toggleSlackMode();
        event->accept();
        return;
    }
    // 第 21 步：Ctrl+M 摸鱼模式开关（漫画 / 小说通用）；Ctrl+E 预留编辑模式入口
    if (event->modifiers() & Qt::ControlModifier) {
        if (key == Qt::Key_M) {
            toggleSlackMode();
            event->accept();
            return;
        }
        if (key == Qt::Key_E) {
            showOsd(L10n::ui(QStringLiteral("编辑模式将在「编辑漫画」阶段接入（Ctrl+E 已预留）")), 2200);
            event->accept();
            return;
        }
    }

    if (m_isComic) {
        const int pc = m_comic.pageCount();
        switch (key) {
        case Qt::Key_G:
            openJumpOverlay();
            break;
        case Qt::Key_M:
            toggleAdPage();
            break;
        case Qt::Key_BracketLeft:
            stepComicPageGap(-1);
            break;
        case Qt::Key_BracketRight:
            stepComicPageGap(1);
            break;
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
                    stopSmoothScroll();
                    m_scrollY = 0.0;
                    m_pageIndex = currentScrollPage();
                    markProgressDirty();
                    update();
                    schedulePreload();
                } else {
                    setComicPage(0, true, -1);
                }
            }
            break;
        case Qt::Key_End:
            if (pc > 0) {
                if (m_comicMode == ComicMode::Scroll) {
                    ensureScrollMetrics();
                    stopSmoothScroll();
                    m_scrollY = m_scrollTops.value(pc - 1, 0.0);
                    clampScroll();
                    m_pageIndex = currentScrollPage();
                    markProgressDirty();
                    update();
                    schedulePreload();
                } else {
                    setComicPage(pc - 1, true, 1);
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
        case Qt::Key_Equal: {
            QPointF anchor(mapFromGlobal(QCursor::pos()));
            if (!m_stageRect.contains(anchor))
                anchor = m_stageRect.center();
            setComicZoomAt(m_zoom * 1.15, anchor);
            break;
        }
        case Qt::Key_Minus: {
            QPointF anchor(mapFromGlobal(QCursor::pos()));
            if (!m_stageRect.contains(anchor))
                anchor = m_stageRect.center();
            setComicZoomAt(m_zoom / 1.15, anchor);
            break;
        }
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
        stopSmoothScroll();
        m_scrollY = 0.0;
        m_smoothScrollTarget = 0.0;
        markProgressDirty();
        update();
        break;
    case Qt::Key_End:
        ensureNovelDoc();
        stopSmoothScroll();
        m_scrollY = m_docMaxScroll;
        m_smoothScrollTarget = m_scrollY;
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
    // 鼠标侧键：后退 / 前进翻页（卷轴和小说按一屏滚动）
    if (event->button() == Qt::BackButton || event->button() == Qt::ForwardButton) {
        if (!m_ready || m_slackMode || m_jumpOpen) {
            event->accept();
            return;
        }
        const bool forward = (event->button() == Qt::ForwardButton);
        if (m_isComic) {
            if (m_comicMode == ComicMode::Scroll)
                scrollComicBy((forward ? 1.0 : -1.0) * m_stageRect.height() * 0.86);
            else if (forward)
                nextComicStep();
            else
                prevComicStep();
        } else {
            novelPageStep(forward);
        }
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPointF pos = event->position();
    m_mousePos = pos;
    if (m_slackMode)
        return;
    if (m_jumpOpen) {
        closeJumpOverlay();
        return;
    }
    rebuildHits();

    if (const Hit *h = hitAt(pos)) {
        if (h->kind == HitKind::Slider) {
            // 设置面板自绘滑条：按下立即跳到对应值并进入拖动；拖动期间不阻塞主线程
            m_pressedKind = HitKind::None;
            m_pressedArg = -1;
            m_settingSliderDragging = true;
            m_activeSettingSlider = h->arg;
            m_geometryDirtyWhileDrag = false;
            setCursor(Qt::PointingHandCursor);
            if (m_settingCommitTimer)
                m_settingCommitTimer->stop();
            if (m_chromeTimer)
                m_chromeTimer->stop();
            applySettingSliderFromX(h->arg, pos.x());
            update();
            return;
        }
        m_pressedKind = h->kind;
        m_pressedArg = h->arg;
        if (h->kind == HitKind::ProgressTrack) {
            // 拖动只更新进度条预览（滑块 + 目标页码气泡），松手才真正跳页：
            // 原来每移动 1 像素就同步解码 / 缩放一次页面，拖动会明显卡顿
            m_draggingSlider = true;
            setCursor(Qt::PointingHandCursor);
            m_sliderDragRatio = qBound(0.0, (pos.x() - m_progressRect.left()) / qMax(1.0, m_progressRect.width()), 1.0);
            if (m_chromeTimer)
                m_chromeTimer->stop();
            if (m_thumbHoverTimer)
                m_thumbHoverTimer->stop();
            if (m_isComic) {
                m_thumbHoverActive = true;
                ensureThumbPreview(m_sliderDragRatio);
            }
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

    // 选集弹层开着：点面板外关掉，点面板内空白不穿透到舞台
    if (m_episodeMenuOpen) {
        if (!m_episodeRect.contains(pos)) {
            closeEpisodeMenu();
        }
        return;
    }

    const Qt::Edges edges = edgesAt(pos);
    if (edges) {
        if (QWindow *wh = windowHandle())
            wh->startSystemResize(edges);
        return;
    }

    // 设置面板开着：点在面板外（非按钮命中）只收起面板，不穿透去翻页
    if (m_settingsOpen && !m_panelRect.contains(pos)) {
        m_settingsOpen = false;
        rebuildHits();
        scheduleChromeHide();
        update();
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
    if (m_slackMode || m_jumpOpen) {
        setHover(HitKind::None, -1);
        setCursor(Qt::ArrowCursor);
        return;
    }

    if (m_settingSliderDragging) {
        setCursor(Qt::PointingHandCursor);
        applySettingSliderFromX(m_activeSettingSlider, pos.x());
        return;
    }

    if (m_draggingSlider) {
        setCursor(Qt::PointingHandCursor);
        if (m_progressRect.width() > 1.0) {
            m_sliderDragRatio = qBound(0.0, (pos.x() - m_progressRect.left()) / m_progressRect.width(), 1.0);
            if (m_isComic)
                ensureThumbPreview(m_sliderDragRatio);
            update();
        }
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

    // 浮层显隐（参考 CDisplayEx / ComicRack 等沉浸式阅读器）：
    //  · 隐藏时：鼠标真正进入顶 / 底 28px 边缘热区才唤出，且需要离开热区再进入才会再次唤出；
    //  · 显示时：在浮层 / 设置面板上移动会重新计时；回到阅读画面则经过短暂宽限（420ms）后收起；
    //  · 静止 2.6 秒也会自动收起；阅读翻页（点击两侧、滚轮、方向键）同样会让浮层尽快退场。
    if (m_ready && !m_tocOpen) {
        const bool hot = inChromeHotZone(pos);
        const bool inTop = m_topBarRect.contains(pos);
        const bool inBottom = m_bottomBarRect.contains(pos);
        if (!m_chromeVisible) {
            if (hot && !m_chromeHotEdge && !m_settingsOpen && !m_episodeMenuOpen && !m_jumpOpen)
                showChrome();
        } else if (!m_settingsOpen && !m_episodeMenuOpen && !m_jumpOpen && !m_stagePanning) {
            if (inTop || inBottom) {
                scheduleChromeHide();          // 在顶栏 / 底栏上操作：重新计时空闲隐藏
            } else if (m_stageRect.contains(pos)) {
                if (!(m_chromeTimer && m_chromeTimer->isActive()
                      && m_chromeTimer->remainingTime() <= kChromeLeaveMs))
                    scheduleChromeHide(kChromeLeaveMs);   // 离开浮层回到画面：稍等片刻收起
            }
        }
        m_chromeHotEdge = hot;
    }

    const Hit *h = hitAt(pos);
    setHover(h ? h->kind : HitKind::None, h ? h->arg : -1);
    if (h && h->kind == HitKind::Slider) {
        setCursor(Qt::PointingHandCursor);
        return;
    }
    if (h && h->kind == HitKind::ProgressTrack) {
        if (m_isComic && !m_draggingSlider) {
            if (!m_thumbHoverActive && m_thumbHoverTimer && !m_thumbHoverTimer->isActive())
                m_thumbHoverTimer->start();
            else if (m_thumbHoverActive)
                ensureThumbPreview(progressHoverRatio());
        }
        update();      // 鼠标沿进度条移动时，文字气泡 / 缩略图预览跟着走
    }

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

    if (m_settingSliderDragging) {
        m_settingSliderDragging = false;
        const int sliderId = m_activeSettingSlider;
        m_activeSettingSlider = -1;
        update();
        if (sliderId == int(SettingSlider::Zoom) || sliderId == int(SettingSlider::PageGap))
            commitGeometrySetting(true);
        return;
    }

    if (m_draggingSlider) {
        m_draggingSlider = false;
        const double ratio = m_sliderDragRatio;
        stopThumbPreview();
        update();
        seekToRatio(ratio);
        scheduleChromeHide();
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
        } else if (rel > 0.72) {
            if (m_isComic) {
                if (m_comicMode != ComicMode::Scroll)
                    nextComicStep();
            } else {
                novelPageStep(true);
            }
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
    if (!m_ready || m_slackMode || m_jumpOpen) {
        event->ignore();
        return;
    }
    const QPointF pos = event->position();
    const int dy = event->angleDelta().y();
    const int py = event->pixelDelta().y();

    if (m_episodeMenuOpen) {
        if (m_episodeRect.contains(pos) && dy != 0)
            scrollEpisodeBy(-dy / 120 * 72);
        event->accept();
        return;
    }

    if (event->modifiers() & Qt::ControlModifier) {
        if (dy != 0) {
            if (m_isComic) {
                const QPointF anchor = m_stageRect.contains(pos) ? pos : m_stageRect.center();
                setComicZoomAt(m_zoom * (dy > 0 ? 1.12 : 1.0 / 1.12), anchor);
            } else
                setNovelFont(m_novelFontPx + (dy > 0 ? 2 : -2));
        }
        event->accept();
        return;
    }

    if (m_isComic) {
        if (m_comicMode == ComicMode::Scroll) {
            if (py != 0)
                scrollComicBy(-double(py));
            else if (dy != 0.0)
                scrollComicBy(-dy / 120.0 * 120.0);
            event->accept();
            return;
        }
        // 高精度滚轮 / 触控板：累计到阈值翻一页；普通滚轮仍按 120 一格
        if (py != 0) {
            m_wheelPixelAccum += py;
            const int steps = m_wheelPixelAccum / kPixelTurnThreshold;
            if (steps != 0) {
                m_wheelPixelAccum -= steps * kPixelTurnThreshold;
                for (int i = 0; i < qAbs(steps); ++i) {
                    if (steps > 0)
                        prevComicStep();
                    else
                        nextComicStep();
                }
            }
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
    if (py != 0)
        novelScrollBy(-double(py));
    else if (dy != 0)
        novelScrollBy(-dy / 120.0 * 110.0);
    event->accept();
}

void ReadingWindow::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    m_chromeHotEdge = false;
    stopThumbPreview();
    setHover(HitKind::None, -1);
    setCursor(Qt::ArrowCursor);
    if (m_chromeVisible && !m_settingsOpen && !m_episodeMenuOpen && !m_tocOpen && m_chromeTimer)
        m_chromeTimer->start(kChromeLeaveMs);
}
