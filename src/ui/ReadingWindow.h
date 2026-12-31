#pragma once

#include "data/Models.h"
#include "reading/ComicDocument.h"
#include "reading/NovelDocument.h"

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <memory>

class AppSettings;
class Database;
class QCloseEvent;
class QKeyEvent;
class QMouseEvent;
class QMoveEvent;
class QPaintEvent;
class QResizeEvent;
class QTextDocument;
class QWheelEvent;

/**
 * 独立阅读窗口（第 11 步）——漫画与小说共用同一个窗口类：
 *
 *  ┌──────────────────────────────────────────────────────┐
 *  │ 顶栏 40px：书名 + 类型角标          [目录]* [—][□][×] │  *小说才有目录
 *  ├──────────────────────────────────────────────────────┤
 *  │ 阅读舞台：                                            │
 *  │   漫画 —— 单页 / 双页（封面单独一页，之后 2 页一组）/ 卷轴  │
 *  │   小说 —— 章节正文（主题 / 字号 / 行距可调）+ 目录抽屉      │
 *  ├──────────────────────────────────────────────────────┤
 *  │ 底栏 38px：页码/章节 · 进度条 · 模式/缩放 或 主题/字号/行距  │
 *  └──────────────────────────────────────────────────────┘
 *
 * 为什么整窗只用一个 QWidget 自绘（没有子控件）：
 *  - 主窗口踩过的坑：分层透明窗口 + 非整数 DPI，子控件局部重绘会在右缘漏 1px 桌面；
 *    阅读窗口是大画布，又经常翻页 / 滚动 / 跟随鼠标高亮，单个 QWidget 每次 update() 整窗重画，
 *    既躲开透底竖线，也不用给每个按钮单独写 QSS
 *  - 代价是所有按钮、进度条、目录行的命中区域要自己算：见 rebuildHits() / Hit
 *
 * 与其余模块的关系：
 *  - 数据：Database（共享主线程连接）、BookDao / FileDao / ChapterDao / ReadingDao
 *  - 偏好：AppSettings —— reading/mode（漫画 single/double/scroll）、reading/novelTheme、
 *          reading/novelFontSize、reading/novelLineHeight、reading/preloadPages、reading/maxWindows
 *  - 进度：读写 reading_progress（漫画 pageIndex/pageCount；小说 chapterIndex/position），
 *          关闭窗口时写一条 reading_history（阅读时长 = 窗口处于激活状态的秒数）并按 historyLimit 裁剪
 *  - 进度在翻页 / 滚动后 500ms 防抖写库，关闭窗口时立即写库
 *
 * 快捷键：
 *  - Esc：关目录 / 退出全屏 / 关闭窗口；F11：全屏切换
 *  - 漫画：← PageUp 上一页；→ PageDown Space 下一页；Home/End 首尾；
 *          F1 单页 / F2 双页 / F3 卷轴；+ - 缩放；0 回到适应；Ctrl+滚轮 缩放；滚轮 翻页（卷轴模式为滚动）
 *  - 小说：← PageUp ↑ 上翻一屏；→ PageDown ↓ Space 下翻一屏（到章首 / 章尾自动跨章）；
 *          Home/End 本章首尾；+ - 调字号；Ctrl+滚轮 调字号
 *  - 鼠标：舞台左右两侧 28% 点击翻页；单页 / 双页放大后可拖动平移；底栏进度条可点击 / 拖动跳转
 */
class ReadingWindow : public QWidget
{
    Q_OBJECT
public:
    explicit ReadingWindow(Database *database, AppSettings *settings, QWidget *parent = nullptr);
    ~ReadingWindow() override;

    /** 载入一本书并恢复上次进度；失败返回 false 并写 error */
    bool loadBook(qint64 bookId, QString *error = nullptr);
    qint64 bookId() const { return m_bookId; }
    bool isReady() const { return m_ready; }

signals:
    /** 窗口关闭（进度与历史已经写完）后发出，主窗口据此刷新书架 / 阅读页 */
    void closed(qint64 bookId);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    enum class ComicMode { Single, Double, Scroll };
    enum class NovelTheme { Paper, Sepia, Night };
    enum class HitKind {
        None,
        Minimize, Maximize, Close, Toc,
        ModeSingle, ModeDouble, ModeScroll,
        ZoomOut, ZoomReset, ZoomIn,
        ThemePaper, ThemeSepia, ThemeNight,
        FontDown, FontUp, LineHeight,
        ProgressTrack, TocRow
    };
    struct Hit
    {
        QRectF rect;
        HitKind kind = HitKind::None;
        int arg = -1;
    };
    /** 一组配色：栏（顶栏 / 底栏）与舞台分开，小说主题同时换舞台和栏的纸色 */
    struct Palette
    {
        QColor barBg, barLine, barText, barMuted, barHover;
        QColor accent, accentSoft, accentSoftLine, accentText;
        QColor stageBg, stageText, stageMuted, track, trackFill;
    };
    struct ScaledEntry
    {
        int page = -1;
        QSize target;
        qreal dpr = 1.0;
        QPixmap pix;
    };

    // ---- 窗口外观 / 布局 ----
    void updateCardGeometry();
    void rebuildShadow();
    void relayout();
    void rebuildHits();
    const Hit *hitAt(const QPointF &pos) const;
    Qt::Edges edgesAt(const QPointF &pos) const;
    bool windowZoomed() const;
    void beginWindowDrag();
    void toggleMaximized();
    void toggleFullscreen();
    Palette palette() const;

    // ---- 绘制 ----
    void paintTopBar(QPainter &p, const Palette &pal);
    void paintBottomBar(QPainter &p, const Palette &pal);
    void paintComic(QPainter &p, const Palette &pal);
    void paintNovel(QPainter &p, const Palette &pal);
    void paintToc(QPainter &p, const Palette &pal);
    void paintError(QPainter &p, const Palette &pal);
    void drawChip(QPainter &p, const QRectF &rect, const QString &text, bool active, bool hover,
                  bool pressed, bool enabled, const Palette &pal) const;
    void drawWinButton(QPainter &p, const QRectF &rect, HitKind kind, bool hover, bool pressed,
                       const Palette &pal) const;

    // ---- 命中与交互 ----
    void activateHit(const Hit &hit);
    void seekToRatio(double ratio);
    void seekFromSliderX(double x);
    void setHover(HitKind kind, int arg);

    // ---- 漫画 ----
    QSize pageSize(int page);
    QSizeF comicContentSize();
    int comicVisibleLastPage();
    QSet<int> comicVisiblePages();
    void clampPan();
    void setComicMode(ComicMode mode, bool persist);
    void setComicPage(int pageIndex, bool resetPan);
    void nextComicStep();
    void prevComicStep();
    void scrollComicBy(double delta);
    void setComicZoom(double zoom);
    QImage imageFor(int page);
    QPixmap scaledPage(int page, const QSize &target);
    void trimImageCache();
    void invalidateScaledCache();
    void schedulePreload();
    void preloadAround();
    void ensureScrollMetrics();
    int currentScrollPage();
    void centerScrollOnPage(int page);
    void clampScroll();

    // ---- 小说 ----
    double currentNovelTextWidth() const;
    void ensureNovelDoc();
    void rebuildNovelDoc(bool keepFraction);
    void setNovelChapter(int chapter, double fraction, bool save);
    void novelScrollBy(double delta);
    void novelPageStep(bool forward);
    void scrollTocBy(double delta);
    void scrollTocToChapter();
    double novelFraction() const;
    int tocMaxScroll() const;
    QRectF tocListRect() const;
    void setNovelFont(int px);
    void cycleNovelLineHeight();
    void setNovelTheme(NovelTheme theme, bool persist);

    // ---- 进度 / 历史 ----
    double progressRatio() const;
    void markProgressDirty();
    void saveProgressNow();
    qint64 currentChapterId() const;
    void addHistoryForSession();

    // ---- 数据 ----
    Database *m_database = nullptr;
    AppSettings *m_settings = nullptr;
    qint64 m_bookId = 0;
    qint64 m_fileId = 0;
    bool m_ready = false;
    bool m_isComic = true;
    Book m_book;
    QList<Chapter> m_chapters;

    ComicDocument m_comic;
    NovelDocument m_novel;

    // ---- 窗口外壳 ----
    QRectF m_cardRect;
    qreal m_rTL = 0, m_rTR = 0, m_rBR = 0, m_rBL = 0;
    QPixmap m_shadow;
    qreal m_shadowDpr = 0;
    QRect m_normalGeometry;
    QRectF m_topBarRect;
    QRectF m_stageRect;
    QRectF m_bottomBarRect;
    QRectF m_tocRect;
    QRectF m_progressRect;        // 视觉上的进度条轨道（高 4px）
    QRectF m_progressHitRect;     // 进度条命中区（高 22px）
    QVector<Hit> m_hits;
    HitKind m_hoverKind = HitKind::None;
    int m_hoverArg = -1;
    HitKind m_pressedKind = HitKind::None;
    int m_pressedArg = -1;

    // ---- 鼠标手势 ----
    bool m_draggingSlider = false;
    bool m_stagePressed = false;
    bool m_stagePanning = false;
    QPointF m_stagePressPos;
    QPointF m_stagePressPan;
    double m_stagePressScrollPanX = 0.0;
    int m_wheelAccum = 0;

    // ---- 漫画状态 ----
    ComicMode m_comicMode = ComicMode::Single;
    int m_pageIndex = 0;
    double m_zoom = 1.0;
    QPointF m_pan;
    QHash<int, QImage> m_images;
    QList<int> m_imageOrder;
    QSet<int> m_failedPages;
    QVector<ScaledEntry> m_scaledCache;
    QHash<int, QSize> m_pageSizes;
    QVector<double> m_scrollHeights;
    QVector<double> m_scrollTops;
    double m_scrollTotalH = 0.0;
    double m_scrollDisplayW = 0.0;
    double m_scrollY = 0.0;            // 卷轴模式（漫画）与小说正文共用的垂直滚动偏移
    double m_scrollPanX = 0.0;
    bool m_scrollMetricsDirty = true;
    bool m_preloadPending = false;
    QSizeF m_lastCacheStageSize;

    // ---- 小说状态 ----
    NovelTheme m_novelTheme = NovelTheme::Paper;
    int m_novelFontPx = 18;
    double m_novelLineHeight = 1.8;
    std::unique_ptr<QTextDocument> m_doc;
    bool m_docDirty = true;
    int m_chapter = 0;
    double m_docMaxScroll = 0.0;
    double m_docTextW = 0.0;
    int m_tocScroll = 0;
    bool m_tocOpen = false;

    // ---- 进度 / 历史 ----
    QTimer *m_saveTimer = nullptr;
    QTimer *m_tickTimer = nullptr;
    qint64 m_sessionSeconds = 0;
    QElapsedTimer m_openedAt;
    bool m_closedNotified = false;
    QString m_error;
};
