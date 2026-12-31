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
constexpr int kTopBarH = 40;
constexpr int kBottomBarH = 38;
constexpr double kStagePad = 16.0;     // 单页 / 双页四周留白
constexpr double kDoubleGap = 10.0;    // 双页中间缝隙
constexpr double kScrollGap = 6.0;     // 卷轴页间距
constexpr double kMinZoom = 0.4;
constexpr double kMaxZoom = 4.0;
constexpr int kTocHeaderH = 44;
constexpr double kTocRowH = 36.0;
constexpr double kTocWidth = 300.0;
constexpr double kNovelTopPad = 34.0;
constexpr double kNovelBottomPad = 46.0;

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

bool ReadingWindow::loadBook(qint64 bookId, QString *error)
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
    std::optional<BookFile> readable;
    for (const BookFile &f : files) {
        if (f.status == FileStatus::Ok) {
            readable = f;
            break;
        }
    }
    if (!readable && !files.isEmpty())
        readable = files.first();
    if (!readable)
        return fail(QStringLiteral("这本书没有可读取的文件记录"));

    const QList<Chapter> chapters = ChapterDao(*m_database).listByBook(bookId);

    m_book = *book;
    m_bookId = bookId;
    m_fileId = readable->id;
    m_chapters = chapters;
    m_isComic = (book->type == BookType::Comic);
    m_error.clear();

    const QString zipEncoding = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
    QString openErr;
    if (m_isComic) {
        if (!m_comic.open(*readable, zipEncoding, &openErr))
            return fail(openErr);
    } else {
        if (!m_novel.open(*readable, &openErr))
            return fail(openErr);
    }

    // ---- 偏好 ----
    const QString modeStr = m_settings ? m_settings->readingMode() : QStringLiteral("single");
    m_comicMode = modeStr == QLatin1String("double") ? ComicMode::Double
            : modeStr == QLatin1String("scroll") ? ComicMode::Scroll : ComicMode::Single;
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

    // ---- 恢复上次进度 ----
    const std::optional<ReadingProgress> saved = ReadingDao(*m_database).progressFor(bookId);
    double novelPos = 0.0;
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        int page = 0;
        if (saved && pc > 0)
            page = qBound(0, saved->pageIndex, pc - 1);
        if (m_comicMode == ComicMode::Double && pc > 0)
            page = ReaderMath::spreadForPage(page, pc, true).first;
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
    return true;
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

    m_topBarRect = QRectF(m_cardRect.left(), m_cardRect.top(), m_cardRect.width(), kTopBarH);
    m_bottomBarRect = QRectF(m_cardRect.left(), m_cardRect.bottom() + 1.0 - kBottomBarH,
                             m_cardRect.width(), kBottomBarH);
    m_stageRect = QRectF(m_cardRect.left(), m_topBarRect.bottom(), m_cardRect.width(),
                         qMax<qreal>(0.0, m_bottomBarRect.top() - m_topBarRect.bottom()));
    m_tocRect = QRectF(m_stageRect.left(), m_stageRect.top(),
                       qMin<qreal>(kTocWidth, m_stageRect.width() * 0.46), m_stageRect.height());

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
    if (m_cardRect.isEmpty())
        return;

    // ---- 顶栏窗口按钮（右 -> 左：关闭 / 最大化 / 最小化）----
    qreal x = m_topBarRect.right() + 1.0;
    auto addWin = [&](HitKind k) {
        x -= 42.0;
        m_hits.append({QRectF(x, m_topBarRect.top(), 42.0, m_topBarRect.height()), k, -1});
    };
    addWin(HitKind::Close);
    addWin(HitKind::Maximize);
    addWin(HitKind::Minimize);

    // ---- 顶栏文字按钮（小说：目录）----
    x -= 8.0;
    if (m_ready && !m_isComic) {
        x -= 48.0;
        m_hits.append({QRectF(x, m_topBarRect.top() + (m_topBarRect.height() - 26.0) / 2.0, 48.0, 26.0),
                       HitKind::Toc, -1});
        x -= 4.0;
    }

    m_progressRect = QRectF();
    m_progressHitRect = QRectF();
    if (!m_ready)
        return;

    const qreal cy = m_bottomBarRect.center().y();
    const qreal btnH = 26.0;
    const qreal top = cy - btnH / 2.0;
    const qreal right = m_bottomBarRect.right() - 14.0;
    auto addBtn = [&](HitKind k, qreal bx, qreal bw, int arg = -1) {
        m_hits.append({QRectF(bx, top, bw, btnH), k, arg});
    };

    qreal controlsLeft = right;
    if (m_isComic) {
        // 缩放组：[−][100%][+]
        const qreal zx = right - (26 + 2 + 52 + 2 + 26);
        addBtn(HitKind::ZoomOut, zx, 26);
        addBtn(HitKind::ZoomReset, zx + 28, 52);
        addBtn(HitKind::ZoomIn, zx + 82, 26);
        // 模式组：[单页][双页][卷轴]
        const qreal mx = zx - 14.0 - (3 * 46 + 2 * 2);
        addBtn(HitKind::ModeSingle, mx, 46);
        addBtn(HitKind::ModeDouble, mx + 48, 46);
        addBtn(HitKind::ModeScroll, mx + 96, 46);
        controlsLeft = mx;
    } else {
        // 主题组：[纸白][暖黄][墨黑]
        const qreal tx = right - (3 * 42 + 2 * 2);
        addBtn(HitKind::ThemePaper, tx, 42);
        addBtn(HitKind::ThemeSepia, tx + 44, 42);
        addBtn(HitKind::ThemeNight, tx + 88, 42);
        // 字号组：[A−][18][A+]
        const qreal fx = tx - 12.0 - (30 + 32 + 30);
        addBtn(HitKind::FontDown, fx, 30);
        addBtn(HitKind::FontUp, fx + 62, 30);
        // 行距
        const qreal lx = fx - 10.0 - 74.0;
        addBtn(HitKind::LineHeight, lx, 74);
        controlsLeft = lx;
    }

    // 进度条：左侧留出页码 / 章节文字的位置
    const qreal leftReserve = m_isComic ? 124.0 : 248.0;
    const qreal sx = m_cardRect.left() + leftReserve;
    const qreal sw = qMax(40.0, controlsLeft - 18.0 - sx);
    m_progressRect = QRectF(sx, cy - 2.0, sw, 4.0);
    m_progressHitRect = QRectF(sx - 4.0, cy - 11.0, sw + 8.0, 22.0);
    m_hits.append({m_progressHitRect, HitKind::ProgressTrack, -1});

    // 目录行（小说 + 目录抽屉打开时）
    if (!m_isComic && m_tocOpen) {
        const QRectF list = tocListRect();
        const int n = m_novel.chapterCount();
        const int firstRow = qMax(0, int((m_tocScroll - 6) / kTocRowH));
        for (int i = firstRow; i < n; ++i) {
            const double y = list.top() + 6.0 + i * kTocRowH - m_tocScroll;
            if (y > list.bottom())
                break;
            m_hits.append({QRectF(m_tocRect.left() + 10.0, y, m_tocRect.width() - 28.0, kTocRowH - 4.0),
                           HitKind::TocRow, i});
        }
    }
}

ReadingWindow::Palette ReadingWindow::palette() const
{
    Palette c;
    // 纸白 + 墨色 + 赭石（应用默认外观）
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
    }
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
    paintTopBar(p, pal);
    paintBottomBar(p, pal);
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

void ReadingWindow::drawWinButton(QPainter &p, const QRectF &rect, HitKind kind, bool hover, bool pressed,
                                  const Palette &pal) const
{
    p.save();
    const bool isClose = (kind == HitKind::Close);
    if (isClose && hover) {
        p.fillRect(rect, QColor(0xc4, 0x45, 0x3a));
        if (pressed)
            p.fillRect(rect, QColor(0, 0, 0, 26));
    } else if (hover) {
        p.fillRect(rect, pal.barHover);
        if (pressed)
            p.fillRect(rect, QColor(28, 26, 21, 22));
    }

    QColor fg = (isClose && hover) ? QColor(Qt::white) : pal.barText;
    p.setPen(QPen(fg, 1.25));
    p.setBrush(Qt::NoBrush);
    const QPointF c = rect.center();
    const qreal cx = c.x(), cy = c.y();
    if (kind == HitKind::Minimize) {
        p.drawLine(QPointF(cx - 5, cy), QPointF(cx + 5, cy));
    } else if (kind == HitKind::Maximize) {
        if (windowZoomed()) {
            p.drawRect(QRectF(cx - 5.5, cy - 2.5, 8, 8));
            p.drawRect(QRectF(cx - 2.5, cy - 5.5, 8, 8));
        } else {
            p.drawRect(QRectF(cx - 4.5, cy - 4.5, 9, 9));
        }
    } else if (kind == HitKind::Close) {
        p.drawLine(QPointF(cx - 4.5, cy - 4.5), QPointF(cx + 4.5, cy + 4.5));
        p.drawLine(QPointF(cx + 4.5, cy - 4.5), QPointF(cx - 4.5, cy + 4.5));
    }
    p.restore();
}

void ReadingWindow::drawChip(QPainter &p, const QRectF &rect, const QString &text, bool active, bool hover,
                             bool pressed, bool enabled, const Palette &pal) const
{
    p.save();
    QColor bg = Qt::transparent;
    QColor border = Qt::transparent;
    QColor fg = enabled ? pal.barMuted : QColor(pal.barMuted.red(), pal.barMuted.green(), pal.barMuted.blue(), 110);
    if (active) {
        bg = pal.accentSoft;
        border = pal.accentSoftLine;
        fg = pal.accentText;
    }
    if (enabled) {
        if (hover) {
            if (active) {
                bg = pal.accentSoft.darker(104);
            } else {
                bg = pal.barHover;
                fg = pal.barText;
            }
        }
        if (pressed)
            bg = active ? pal.accentSoft.darker(110) : QColor(28, 26, 21, 30);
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
    p.setFont(uiFont(11, active));
    p.setPen(fg);
    p.drawText(rect, Qt::AlignCenter, text);
    p.restore();
}

void ReadingWindow::paintTopBar(QPainter &p, const Palette &pal)
{
    p.fillRect(m_topBarRect, pal.barBg);
    p.fillRect(QRectF(m_topBarRect.left(), m_topBarRect.bottom() - 1.0, m_topBarRect.width(), 1.0), pal.barLine);

    // 右侧按钮留给标题的空间：3 个窗口按钮 + 小说时的「目录」
    qreal rightLimit = m_topBarRect.right() - 3 * 42.0 - 8.0;
    if (m_ready && !m_isComic)
        rightLimit -= 48.0 + 4.0;

    // 类型角标
    const QString badge = m_ready ? (m_isComic ? QStringLiteral("漫画") : QStringLiteral("小说")) : QStringLiteral("阅读");
    const QFont badgeFont = uiFont(10, true);
    const QFontMetricsF bfm(badgeFont);
    const qreal bw = bfm.horizontalAdvance(badge) + 16.0;
    const QRectF badgeRect(rightLimit - bw, m_topBarRect.top() + (kTopBarH - 18.0) / 2.0, bw, 18.0);

    // 书名
    const QString title = m_ready ? m_book.title : QStringLiteral("墨卷阅读");
    const QFont titleFont = uiFont(13, true);
    const QRectF titleRect(m_topBarRect.left() + 18.0, m_topBarRect.top(),
                           qMax(20.0, badgeRect.left() - 12.0 - (m_topBarRect.left() + 18.0)), kTopBarH);
    p.setFont(titleFont);
    p.setPen(pal.barText);
    p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetricsF(titleFont).elidedText(title, Qt::ElideRight, titleRect.width()));

    // 角标底
    QPainterPath badgePath;
    badgePath.addRoundedRect(badgeRect.adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
    const bool novelAccent = m_ready && !m_isComic;
    p.fillPath(badgePath, novelAccent ? pal.accentSoft : pal.barHover);
    p.setPen(QPen(novelAccent ? pal.accentSoftLine : pal.barLine, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(badgePath);
    p.setFont(badgeFont);
    p.setPen(novelAccent ? pal.accentText : pal.barMuted);
    p.drawText(badgeRect, Qt::AlignCenter, badge);

    // 按钮
    for (const Hit &h : m_hits) {
        const bool hover = (m_hoverKind == h.kind && m_hoverArg == h.arg);
        const bool pressed = (m_pressedKind == h.kind && m_pressedArg == h.arg);
        if (h.kind == HitKind::Minimize || h.kind == HitKind::Maximize || h.kind == HitKind::Close) {
            drawWinButton(p, h.rect, h.kind, hover, pressed, pal);
        } else if (h.kind == HitKind::Toc) {
            if (m_tocOpen) {
                drawChip(p, h.rect, QStringLiteral("目录"), true, hover, pressed, true, pal);
            } else {
                drawChip(p, h.rect, QStringLiteral("目录"), false, hover, pressed, true, pal);
            }
        }
    }
}

void ReadingWindow::paintBottomBar(QPainter &p, const Palette &pal)
{
    p.fillRect(m_bottomBarRect, pal.barBg);
    p.fillRect(QRectF(m_bottomBarRect.left(), m_bottomBarRect.top(), m_bottomBarRect.width(), 1.0), pal.barLine);
    if (!m_ready)
        return;

    // ---- 左侧：页码 / 章节 ----
    const QFont infoFont = uiFont(11);
    const QRectF infoRect(m_bottomBarRect.left() + 18.0, m_bottomBarRect.top(),
                          qMax(20.0, m_progressRect.left() - 10.0 - (m_bottomBarRect.left() + 18.0)),
                          m_bottomBarRect.height());
    QString info;
    if (m_isComic) {
        const int pc = m_comic.pageCount();
        if (m_comicMode == ComicMode::Double) {
            const auto sp = ReaderMath::spreadForPage(m_pageIndex, pc, true);
            info = sp.second >= 0 ? QStringLiteral("第 %1–%2 / %3 页").arg(sp.first + 1).arg(sp.second + 1).arg(pc)
                                  : QStringLiteral("第 %1 / %2 页").arg(sp.first + 1).arg(pc);
        } else if (m_comicMode == ComicMode::Scroll) {
            info = QStringLiteral("第 %1 / %2 页 · 卷轴").arg(qBound(0, m_pageIndex, qMax(0, pc - 1)) + 1).arg(pc);
        } else {
            info = QStringLiteral("第 %1 / %2 页").arg(qBound(0, m_pageIndex, qMax(0, pc - 1)) + 1).arg(pc);
        }
    } else {
        const QString head = QStringLiteral("第 %1 / %2 章").arg(m_chapter + 1).arg(m_novel.chapterCount());
        info = QFontMetricsF(infoFont).elidedText(head + QStringLiteral(" · ") + m_novel.chapterTitle(m_chapter),
                                                  Qt::ElideRight, infoRect.width());
    }
    p.setFont(infoFont);
    p.setPen(pal.barMuted);
    p.drawText(infoRect, Qt::AlignVCenter | Qt::AlignLeft, info);

    // ---- 进度条 ----
    const double ratio = progressRatio();
    QPainterPath trackPath;
    trackPath.addRoundedRect(m_progressRect, 2, 2);
    p.fillPath(trackPath, pal.track);
    const double fillW = qMax(0.0, m_progressRect.width() * ratio);
    if (fillW > 0.5) {
        QPainterPath fillPath;
        fillPath.addRoundedRect(QRectF(m_progressRect.left(), m_progressRect.top(),
                                       qMax(4.0, fillW), m_progressRect.height()), 2, 2);
        p.fillPath(fillPath, pal.trackFill);
    }
    if (m_hoverKind == HitKind::ProgressTrack || m_draggingSlider) {
        p.setPen(Qt::NoPen);
        p.setBrush(pal.trackFill);
        p.drawEllipse(QPointF(m_progressRect.left() + fillW, m_progressRect.center().y()), 5.0, 5.0);
    }

    // ---- 右侧控件 ----
    const QRectF fontDownRect = [this]() -> QRectF {
        for (const Hit &h : m_hits) if (h.kind == HitKind::FontDown) return h.rect;
        return QRectF();
    }();
    const QRectF fontUpRect = [this]() -> QRectF {
        for (const Hit &h : m_hits) if (h.kind == HitKind::FontUp) return h.rect;
        return QRectF();
    }();

    for (const Hit &h : m_hits) {
        if (h.kind == HitKind::ProgressTrack || h.kind == HitKind::TocRow)
            continue;
        const bool hover = (m_hoverKind == h.kind && m_hoverArg == h.arg);
        const bool pressed = (m_pressedKind == h.kind && m_pressedArg == h.arg);
        switch (h.kind) {
        case HitKind::ModeSingle:
            drawChip(p, h.rect, QStringLiteral("单页"), m_comicMode == ComicMode::Single, hover, pressed, true, pal);
            break;
        case HitKind::ModeDouble:
            drawChip(p, h.rect, QStringLiteral("双页"), m_comicMode == ComicMode::Double, hover, pressed, true, pal);
            break;
        case HitKind::ModeScroll:
            drawChip(p, h.rect, QStringLiteral("卷轴"), m_comicMode == ComicMode::Scroll, hover, pressed, true, pal);
            break;
        case HitKind::ZoomOut:
            drawChip(p, h.rect, QStringLiteral("−"), false, hover, pressed, m_zoom > kMinZoom + 0.001, pal);
            break;
        case HitKind::ZoomReset:
            drawChip(p, h.rect, QStringLiteral("%1%").arg(qRound(m_zoom * 100.0)), false, hover, pressed, true, pal);
            break;
        case HitKind::ZoomIn:
            drawChip(p, h.rect, QStringLiteral("+"), false, hover, pressed, m_zoom < kMaxZoom - 0.001, pal);
            break;
        case HitKind::ThemePaper:
            drawChip(p, h.rect, QStringLiteral("纸白"), m_novelTheme == NovelTheme::Paper, hover, pressed, true, pal);
            break;
        case HitKind::ThemeSepia:
            drawChip(p, h.rect, QStringLiteral("暖黄"), m_novelTheme == NovelTheme::Sepia, hover, pressed, true, pal);
            break;
        case HitKind::ThemeNight:
            drawChip(p, h.rect, QStringLiteral("墨黑"), m_novelTheme == NovelTheme::Night, hover, pressed, true, pal);
            break;
        case HitKind::FontDown:
            drawChip(p, h.rect, QStringLiteral("A−"), false, hover, pressed,
                     m_novelFontPx > AppSettings::kMinNovelFontSize, pal);
            break;
        case HitKind::FontUp:
            drawChip(p, h.rect, QStringLiteral("A+"), false, hover, pressed,
                     m_novelFontPx < AppSettings::kMaxNovelFontSize, pal);
            break;
        case HitKind::LineHeight:
            drawChip(p, h.rect, QStringLiteral("行距 %1").arg(m_novelLineHeight, 0, 'f', 1), false, hover, pressed, true, pal);
            break;
        default:
            break;
        }
    }

    // 字号数值（A− 与 A+ 之间）
    if (!m_isComic && !fontDownRect.isEmpty() && !fontUpRect.isEmpty()) {
        const QRectF numRect(fontDownRect.right() + 2.0, fontDownRect.top(),
                             qMax(0.0, fontUpRect.left() - fontDownRect.right() - 4.0), fontDownRect.height());
        p.setFont(uiFont(11, true));
        p.setPen(pal.barText);
        p.drawText(numRect, Qt::AlignCenter, QString::number(m_novelFontPx));
    }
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

    // ---- 单页 / 双页 ----
    QVector<int> pages;
    if (m_comicMode == ComicMode::Double) {
        const auto sp = ReaderMath::spreadForPage(m_pageIndex, pc, true);
        pages.append(sp.first);
        if (sp.second >= 0)
            pages.append(sp.second);
    } else {
        pages.append(qBound(0, m_pageIndex, pc - 1));
    }

    const double availW = qMax(1.0, stage.width() - 2.0 * kStagePad);
    const double availH = qMax(1.0, stage.height() - 2.0 * kStagePad);
    const double boxW = (m_comicMode == ComicMode::Double) ? qMax(1.0, (availW - kDoubleGap) / 2.0) : availW;

    QVector<QSize> targets;
    double totalW = 0.0;
    for (int pg : pages) {
        const QSize sz = pageSize(pg);
        const double fit = qMin(boxW / qMax(1, sz.width()), availH / qMax(1, sz.height()));
        const QSize t(qMax(1, qRound(sz.width() * fit * m_zoom)), qMax(1, qRound(sz.height() * fit * m_zoom)));
        targets.append(t);
        totalW += t.width();
    }
    if (pages.size() == 2)
        totalW += kDoubleGap;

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
        x += t.width() + kDoubleGap;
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
    const double availW = qMax(1.0, m_stageRect.width() - 2.0 * kStagePad);
    const double availH = qMax(1.0, m_stageRect.height() - 2.0 * kStagePad);
    auto fitSize = [this, availH](int page, double boxW) {
        const QSize sz = pageSize(page);
        const double fit = qMin(boxW / qMax(1, sz.width()), availH / qMax(1, sz.height()));
        return QSizeF(sz.width() * fit * m_zoom, sz.height() * fit * m_zoom);
    };
    if (m_comicMode == ComicMode::Double) {
        const int pc = m_comic.pageCount();
        const auto sp = ReaderMath::spreadForPage(m_pageIndex, pc, true);
        const double boxW = qMax(1.0, (availW - kDoubleGap) / 2.0);
        const QSizeF s1 = fitSize(sp.first, boxW);
        if (sp.second >= 0) {
            const QSizeF s2 = fitSize(sp.second, boxW);
            return QSizeF(s1.width() + kDoubleGap + s2.width(), qMax(s1.height(), s2.height()));
        }
        return s1;
    }
    return fitSize(qBound(0, m_pageIndex, m_comic.pageCount() - 1), availW);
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
        const auto sp = ReaderMath::spreadForPage(m_pageIndex, pc, true);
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
        const auto sp = ReaderMath::spreadForPage(m_pageIndex, pc, true);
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
        const auto sp = ReaderMath::spreadForPage(m_pageIndex, pc, true);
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
        m_pageIndex = ReaderMath::spreadForPage(m_pageIndex, pc, true).first;
    m_pageIndex = qBound(0, m_pageIndex, pc - 1);
    if (mode == ComicMode::Scroll) {
        ensureScrollMetrics();
        centerScrollOnPage(m_pageIndex);
    }
    if (persist && m_settings)
        m_settings->setReadingMode(mode == ComicMode::Double ? QStringLiteral("double")
                                 : mode == ComicMode::Scroll ? QStringLiteral("scroll")
                                 : QStringLiteral("single"));
    clampPan();
    rebuildHits();
    markProgressDirty();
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
        m_pageIndex = ReaderMath::spreadForPage(pageIndex, pc, true).first;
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
        const int next = ReaderMath::nextSpreadStart(m_pageIndex, pc, true);
        if (next != m_pageIndex)
            setComicPage(next, true);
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
        const int prev = ReaderMath::prevSpreadStart(m_pageIndex, pc, true);
        if (prev != m_pageIndex)
            setComicPage(prev, true);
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
    m_scrollDisplayW = qMax(80.0, stageW * m_zoom);
    m_scrollTops.resize(pc);
    m_scrollHeights.resize(pc);
    double y = 0.0;
    for (int i = 0; i < pc; ++i) {
        const QSize sz = pageSize(i);
        const double h = qMax(1.0, std::floor(m_scrollDisplayW * double(sz.height()) / double(qMax(1, sz.width())) + 0.5));
        m_scrollTops[i] = y;
        m_scrollHeights[i] = h;
        y += h + kScrollGap;
    }
    m_scrollTotalH = qMax(0.0, y - kScrollGap + 24.0);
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
    const double pad = m_stageRect.width() > 700.0 ? 72.0 : 36.0;
    return qMax(220.0, qMin(720.0, m_stageRect.width() - 2.0 * pad));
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
    p.fillRect(dr, pal.barBg);
    p.fillRect(QRectF(dr.right() - 1.0, dr.top(), 1.0, dr.height()), pal.barLine);

    // 标题
    p.setFont(uiFont(12, true));
    p.setPen(pal.barText);
    p.drawText(QRectF(dr.left() + 18.0, dr.top(), dr.width() - 36.0, kTocHeaderH),
               Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("目录 · 共 %1 章").arg(m_novel.chapterCount()));
    p.fillRect(QRectF(dr.left(), dr.top() + kTocHeaderH - 1.0, dr.width() - 1.0, 1.0), pal.barLine);

    // 列表
    const QRectF list = tocListRect();
    p.save();
    p.setClipRect(list);
    const QFont listFont = uiFont(12);
    const QFont curFont = uiFont(12, true);
    const QFontMetricsF listFm(listFont);
    const QFontMetricsF curFm(curFont);
    const int n = m_novel.chapterCount();
    const int firstRow = qMax(0, int((m_tocScroll - 6) / kTocRowH));
    for (int i = firstRow; i < n; ++i) {
        const double y = list.top() + 6.0 + i * kTocRowH - m_tocScroll;
        if (y > list.bottom())
            break;
        const QRectF row(dr.left() + 10.0, y, dr.width() - 28.0, kTocRowH - 4.0);
        const bool cur = (i == m_chapter);
        const bool hov = (m_hoverKind == HitKind::TocRow && m_hoverArg == i);
        if (cur) {
            QPainterPath rp;
            rp.addRoundedRect(row, 7, 7);
            p.fillPath(rp, pal.accentSoft);
        } else if (hov) {
            QPainterPath rp;
            rp.addRoundedRect(row, 7, 7);
            p.fillPath(rp, pal.barHover);
        }
        p.setFont(cur ? curFont : listFont);
        p.setPen(cur ? pal.accentText : (hov ? pal.barText : pal.barMuted));
        const QString text = QStringLiteral("%1  %2").arg(i + 1, 2).arg(m_novel.chapterTitle(i));
        const QString shown = (cur ? curFm : listFm).elidedText(text, Qt::ElideRight, row.width() - 20.0);
        p.drawText(QRectF(row.left() + 10.0, row.top(), row.width() - 20.0, row.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, shown);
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

void ReadingWindow::cycleNovelLineHeight()
{
    const double presets[3] = {1.4, 1.8, 2.2};
    double next = presets[0];
    for (double v : presets) {
        if (v > m_novelLineHeight + 0.01) {
            next = v;
            break;
        }
    }
    if (qFuzzyCompare(next, m_novelLineHeight))
        return;
    m_novelLineHeight = next;
    if (m_settings)
        m_settings->setNovelLineHeight(next);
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
    if (m_isComic)
        return ReaderMath::comicPercent(m_pageIndex, m_comic.pageCount()) / 100.0;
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
        pr.pageIndex = qBound(0, m_pageIndex, qMax(0, pc - 1));
        pr.pageCount = pc;
        pr.chapterId = m_chapters.isEmpty() ? 0 : m_chapters.first().id;
        pr.chapterIndex = 0;
        pr.position = 0.0;
        pr.percent = ReaderMath::comicPercent(pr.pageIndex, pc);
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
        e.detail = pc > 0 ? QStringLiteral("第 %1 页").arg(page + 1) : QStringLiteral("漫画");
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
        int target = 0;
        if (m_comicMode == ComicMode::Scroll)
            target = qBound(0, int(std::floor(ratio * pc)), pc - 1);
        else
            target = qBound(0, int(std::floor(ratio * pc)), pc - 1);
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
    case HitKind::Toc:
        if (!m_isComic) {
            m_tocOpen = !m_tocOpen;
            if (m_tocOpen)
                scrollTocToChapter();
            else
                m_tocScroll = 0;
            rebuildHits();
            update();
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
    case HitKind::LineHeight:
        cycleNovelLineHeight();
        break;
    case HitKind::TocRow:
        setNovelChapter(hit.arg, 0.0, true);
        m_tocOpen = false;
        m_tocScroll = 0;
        rebuildHits();
        update();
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
        if (m_ready && !m_isComic && m_tocOpen) {
            m_tocOpen = false;
            m_tocScroll = 0;
            rebuildHits();
            update();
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

    const Qt::Edges edges = edgesAt(pos);
    if (edges) {
        if (QWindow *wh = windowHandle())
            wh->startSystemResize(edges);
        return;
    }
    if (m_topBarRect.contains(pos)) {
        beginWindowDrag();
        return;
    }
    if (m_stageRect.contains(pos) && m_ready) {
        if (!m_isComic && m_tocOpen && m_tocRect.contains(pos))
            return;   // 目录抽屉里的空白处：不翻页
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

    if (m_draggingSlider) {
        seekFromSliderX(pos.x());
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

    const Hit *h = hitAt(pos);
    setHover(h ? h->kind : HitKind::None, h ? h->arg : -1);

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
        if (!m_isComic && m_tocOpen && m_tocRect.contains(pos))
            return;
        const double rel = (pos.x() - m_stageRect.left()) / qMax(1.0, m_stageRect.width());
        if (m_isComic) {
            if (m_comicMode == ComicMode::Scroll)
                return;
            if (rel < 0.28)
                prevComicStep();
            else if (rel > 0.72)
                nextComicStep();
        } else {
            if (rel < 0.28)
                novelPageStep(false);
            else if (rel > 0.72)
                novelPageStep(true);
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
    if (m_topBarRect.contains(pos))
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
    if (m_tocOpen && m_tocRect.contains(pos)) {
        if (dy != 0)
            scrollTocBy(-dy / 120.0 * 90.0);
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
}
