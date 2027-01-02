#pragma once

#include "data/Models.h"
#include "reading/ComicSeries.h"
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

#include <atomic>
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
class QThreadPool;
class QWheelEvent;

/**
 * 独立阅读窗口（第 11 步；第 11 步修订：全幅阅读 + 自动隐藏的浮层工具条）——漫画与小说共用：
 *
 *   ┌──────────────────────────────────────────────────────┐
 *   │ 画面 / 正文铺满整个窗口（圆角卡片，无固定顶栏底栏）            │
 *   │                                                        │
 *   │  鼠标移到顶边 / 底边，或点一下画面中间，浮层出现：             │
 *   │   顶：书名                                   [—][□][×]  │
 *   │   底：页码 / 章节 ─── 细进度条 ─────────── [⚙] 或 [目录][Aa] │
 *   │   设置面板（漫画：阅读模式 + 缩放；小说：字号 + 行距 + 主题）   │
 *   │  鼠标离开 / 2.6 秒不动，浮层自己消失（设置面板开着时不隐藏）     │
 *   └──────────────────────────────────────────────────────┘
 *
 * 与旧版的区别：旧版顶栏 40px + 底栏 38px 永久占位，舞台被夹在中间，底下还排满了
 * 模式 / 缩放 / 主题 / 字号 / 行距一整排按钮——像工具栏而不是阅读器。现在画面铺满窗口，
 * 工具条是半透明浮层（漫画用上下渐变压暗，小说用主题色实底条），不阅读时就藏起来。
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
 *  - Esc：关设置面板 / 目录 / 退出全屏 / 关闭窗口；F11：全屏切换
 *  - 漫画：← PageUp 上一页；→ PageDown Space 下一页；Home/End 首尾；
 *          F1 单页 / F2 双页 / F3 卷轴；+ - 缩放；0 回到适应；Ctrl+滚轮 缩放；滚轮 翻页（卷轴模式为滚动）
 *  - 小说：← PageUp ↑ 上翻一屏；→ PageDown ↓ Space 下翻一屏（到章首 / 章尾自动跨章）；
 *          Home/End 本章首尾；+ - 调字号；Ctrl+滚轮 调字号
 *  - 鼠标：左右两侧 28% 点击翻页；中间点击显示 / 隐藏浮层；放大后可拖动平移；
 *          底栏进度条可点击 / 拖动跳转
 */
class ReadingWindow : public QWidget
{
    Q_OBJECT
public:
    explicit ReadingWindow(Database *database, AppSettings *settings, QWidget *parent = nullptr);
    ~ReadingWindow() override;

    /** 载入一本书并恢复上次进度；失败返回 false 并写 error */
    bool loadBook(qint64 bookId, QString *error = nullptr);
    /** 从指定分集（BookFile id）的第一页开始阅读；startFileId <= 0 时等价于恢复上次进度 */
    bool loadBook(qint64 bookId, qint64 startFileId, QString *error = nullptr);
    /** 已打开的阅读窗口跳到指定分集的第一页 */
    bool jumpToFile(qint64 fileId);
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
        Minimize, Maximize, Close, Toc, Settings, EpisodeMenu, SlackMode,
        ModeSingle, ModeDouble, ModeScroll,
        Slider, AutoTurn,
        ThemePaper, ThemeSepia, ThemeNight,
        BgColor, MarkAd,
        ProgressTrack, TocRow, EpisodeRow
    };
    enum class SettingSlider {
        Zoom, PageGap, Brightness, Contrast, FontSize, LineHeight
    };
    struct Hit
    {
        QRectF rect;
        HitKind kind = HitKind::None;
        int arg = -1;
    };
    /** 一组配色：漫画浮层用浅色字 + 渐变压暗，小说浮层用主题色实底条 */
    struct Palette
    {
        QColor barBg, barLine, barText, barMuted, barHover;
        QColor accent, accentSoft, accentSoftLine, accentText;
        QColor stageBg, stageText, stageMuted, track, trackFill;
        // 浮层（顶 / 底条 + 设置面板）
        QColor chromeFg, chromeMuted, chromeHover;
        QColor chromeTrack, chromeFill;
        QColor panelBg, panelBorder;
        bool chromeSolid = false;   // true：小说，主题色实底条 + 细线；false：漫画，上下渐变
    };
    struct ScaledEntry
    {
        int page = -1;
        QSize target;
        qreal dpr = 1.0;
        quint64 epoch = 0;
        QImage base;            // 未调色的卷轴页底图（与单页 / 双页一致，调色在绘制时即时重算）
        QPixmap pix;
        int toneBr = -1;
        int toneCt = -1;
        QColor toneBg;
    };
    /** 单页 / 双页的一整组跨页图：解码、缩放、拼合在后台完成；调色在 GUI 侧按需从底图快速重算 */
    struct SpreadEntry
    {
        int start = -1;
        QVector<int> pages;
        quint64 epoch = 0;
        QImage base;            // 未调色的透明底合成图（亮度/对比度/底色变化时直接重调，不重新解码）
        QPixmap pix;            // base 按当前调色参数生成的结果
        QSizeF logicalSize;
        qreal dpr = 1.0;
        double zoom = 1.0;
        int gap = 0;
        int toneBr = 100;
        int toneCt = 100;
        QColor toneBg;
        bool failed = false;
        bool lowRes = false;    // 先到的模糊预览（低分辨率），清晰帧到达后原地替换
    };
    /** 进度条悬停 / 拖动时的缩略图预览（后台只解码拼图，调色延迟到绘制时） */
    struct ThumbEntry
    {
        QImage base;
        QPixmap pix;
        QSizeF logicalSize;
        qreal dpr = 1.0;
        int toneBr = -1;
        int toneCt = -1;
        QColor toneBg;
    };
    /** 后台渲染任务回传结果（纯数据，可跨线程传递） */
    struct PagedRenderResult
    {
        quint64 epoch = 0;
        quint64 preloadJobId = 0;
        int start = -1;
        QVector<int> pages;
        QVector<QSize> nativeSizes;
        QImage image;
        QSizeF logicalSize;
        double zoom = 1.0;      // 本张底图实际按哪个缩放渲染（不能读处理结果时的 m_zoom，缩放可能已变）
        int gap = 0;
        qreal dpr = 1.0;
        bool failed = false;
        bool preload = false;
        bool lowRes = false;    // true：快速低清预览任务
    };
    struct ScaledRenderResult
    {
        quint64 epoch = 0;
        quint64 preloadJobId = 0;
        int page = -1;
        QSize target;
        qreal dpr = 1.0;
        QImage image;
        QSize nativeSize;
        bool failed = false;
        bool preload = false;
        QString key;
    };
    struct ThumbRenderResult
    {
        quint64 serial = 0;
        int key = -1;
        QVector<int> pages;
        QVector<QSize> nativeSizes;
        QImage image;
        bool failed = false;
    };
    /**
     * 漫画进度条当前集内的一段：
     *  - 一段只覆盖当前这一集的若干阅读单元（单页 / 卷轴按页，双页按跨页）；
     *  - 100 个单元以内通常一单元一段；超过 100 单元或窗口较窄时按相邻单元自适应合并成段；
     *  - unitBegin / unitEnd 是集内阅读单元下标（0 起，均含），用于分段内精确映射到页 / 跨页。
     */
    struct ComicProgressSegment
    {
        int episode = -1;
        int start = 0;      // 当前集起始全局页号
        int count = 0;      // 当前集总页数
        int unitBegin = 0;  // 本段覆盖的首个阅读单元下标
        int unitEnd = 0;    // 本段覆盖的最后一个阅读单元下标（含）
        int unitCount = 1;  // 当前集总阅读单元数
        double x = 0.0;
        double width = 0.0;
    };
    /** 进度条某个比例对应的目标页 / 双页跨页（气泡文案与缩略图预览共用同一套换算） */
    struct ComicProgressTarget
    {
        int episode = -1;
        int start = 0;
        int count = 0;
        int local = 0;
        int unit = -1;      // 命中的集内阅读单元下标
        QVector<int> pages;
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

    // ---- 浮层（自动隐藏的工具条 / 设置面板 / 目录）----
    void showChrome();
    void hideChrome();
    void scheduleChromeHide(int delayMs = 0);
    void toggleChrome();
    bool inChromeHotZone(const QPointF &pos) const;
    void noteReadingNavigation();
    void toggleSettings();
    void closeToc();
    void toggleEpisodeMenu();
    void closeEpisodeMenu();
    void toggleSlackMode();
    void openJumpOverlay();
    void closeJumpOverlay();
    void commitJump();
    void restartAutoTimer();
    void setAutoTurnSeconds(int seconds);
    // 第 21 步：快捷键反馈用轻量 OSD（主题墨色圆角气泡，1.8 秒后自动消失）
    void showOsd(const QString &text, int ms = 1800);

    // ---- 绘制 ----
    void paintChrome(QPainter &p, const Palette &pal);
    void paintPanel(QPainter &p, const Palette &pal);
    void paintEpisodeMenu(QPainter &p, const Palette &pal);
    void paintJumpOverlay(QPainter &p, const Palette &pal);
    void paintSlackCover(QPainter &p);
    void paintOsd(QPainter &p) const;
    void paintClockBattery(QPainter &p, const Palette &pal);
    QString bottomInfoText() const;
    void paintComic(QPainter &p, const Palette &pal);
    void paintNovel(QPainter &p, const Palette &pal);
    void paintToc(QPainter &p, const Palette &pal);
    void paintError(QPainter &p, const Palette &pal);
    void drawSegChip(QPainter &p, const QRectF &rect, const QString &text, bool active, bool hover,
                     bool pressed, bool enabled, const Palette &pal) const;
    void drawThemeChip(QPainter &p, const QRectF &rect, const QString &text, const QColor &swatch,
                       bool active, bool hover, bool pressed, const Palette &pal) const;
    void drawIconButton(QPainter &p, const QRectF &rect, HitKind kind, bool hover, bool pressed,
                        const Palette &pal) const;
    void drawSlider(QPainter &p, const QRectF &rect, double ratio, const Palette &pal);
    void drawThumbPreview(QPainter &p, const QRectF &track, qreal cy, double hoverRatio, const Palette &pal);
    void drawSettingSlider(QPainter &p, const QRectF &rect, double ratio, bool hover, bool pressed,
                           const QString &valueText, const Palette &pal) const;
    QString progressBubbleText(double ratio) const;
    ComicProgressTarget comicProgressTarget(double ratio) const;
    QVector<ComicProgressSegment> comicProgressSegments() const;
    ComicProgressTarget comicTargetFromSegments(const QVector<ComicProgressSegment> &segs, double ratio) const;
    double comicProgressBarRatioForCurrent() const;
    int progressCurrentPage() const;
    QString pageLabelForSpread(int start) const;
    void drawStageLoading(QPainter &p, bool withText, const Palette &pal) const;
    void drawLoadingIndicator(QPainter &p, const QString &text, const Palette &pal) const;
    void syncLoadingSpinner(bool visible);

    // ---- 命中与交互 ----
    void activateHit(const Hit &hit);
    void seekToRatio(double ratio);
    void seekFromSliderX(double x);
    void setHover(HitKind kind, int arg);
    void applySettingSliderFromX(int sliderId, double x);
    double settingSliderRatio(SettingSlider id) const;
    QString settingSliderValueText(SettingSlider id) const;
    void commitGeometrySetting(bool immediate);
    void clearThumbCache();
    void applySpreadTone(SpreadEntry &e) const;
    void applyThumbTone(ThumbEntry &e) const;
    void applyScaledTone(ScaledEntry &e) const;
    bool spreadReady(int start) const;
    bool spreadPreviewReady(int start) const;

    // ---- 漫画 ----
    QSize pageSize(int page);
    std::pair<int, int> comicSpread(int page) const;
    int comicEpisodeStart(int episode) const;
    int comicEpisodeCount(int episode) const;
    QSizeF comicContentSize();
    int comicVisibleLastPage();
    QSet<int> comicVisiblePages();
    void clampPan();
    void setComicMode(ComicMode mode, bool persist);
    void setComicPageGap(int gap);
    void stepComicPageGap(int direction);
    void setReadingBrightness(int percent);
    void setReadingContrast(int percent);
    void setStageBg(const QColor &color);
    void setComicPage(int pageIndex, bool resetPan, int flipDir = 0);
    int nextComicTarget(int from) const;
    int prevComicTarget(int from) const;
    void jumpToEpisode(int episode);
    QRectF episodeListRect() const;
    int episodeMaxScroll() const;
    void scrollEpisodeBy(int delta);
    bool isAdPage(int page) const;
    bool currentSpreadIsAd() const;
    void toggleAdPage();
    void nextComicStep();
    void prevComicStep();
    void scrollComicBy(double delta);
    void setComicZoom(double zoom);    // 以舞台中心为锚点（设置面板滑条 / 复位）
    void setComicZoomAt(double zoom, const QPointF &anchor); // 以指定舞台坐标（鼠标位置）为锚点
    QPixmap scrollScaledPage(int page, const QSize &target);
    void invalidateScaledCache();
    void resetComicRendering();       // 换书时清空缓存、在途任务与预览状态
    void schedulePreload();
    void pumpPreload();
    int canonicalSpreadStart(int pageIndex) const;
    SpreadEntry *spreadEntry(int start);
    void insertSpreadEntry(const SpreadEntry &entry);
    void trimSpreadCache();
    QSet<int> protectedSpreadStarts() const;
    void ensureSpreadRender(int start, bool foreground);
    void submitPagedRender(int start, bool preload);
    void submitPagedJob(int start, bool preload, bool lowRes);
    void submitScaledRender(int page, const QSize &target, bool preload);
    void submitThumbRender(int key, const QVector<int> &pages);
    void releaseRenderPools();
    void handlePagedResult(const PagedRenderResult &r);
    void handleScaledResult(const ScaledRenderResult &r);
    void handleThumbResult(const ThumbRenderResult &r);
    void showCurrentPagedSpread(int flipDir);
    void startEnterAnimation(int targetStart);
    void ensureScrollMetrics();
    int currentScrollPage();
    void centerScrollOnPage(int page);
    void clampScroll();

    // 进度条缩略图预览（悬停停留后 / 拖动立刻出现；后台小图解码，只保留最新等待目标）
    void ensureThumbPreview(double ratio);
    void stopThumbPreview();
    bool thumbPreviewActive() const;
    double progressHoverRatio() const;
    QString scaledCacheKey(int page, const QSize &target, qreal dpr) const;

    // 翻页过渡（单页 / 双页：相邻页滑动，跨页大跳用柔和淡入 + 轻微缩放）
    QVector<int> spreadPages(int pageIndex) const;
    void drawSpreadEntry(QPainter &p, const SpreadEntry &entry, const QPointF &offset, qreal opacity,
                         qreal scale, const Palette &pal) const;
    void startFlipAnimation(int fromPage, int direction, bool jumpStyle = false);
    void stopFlipAnimation();
    void tickFlipAnimation();

    // 单页 / 双页 / 卷轴切换时的过渡底图：先盖住旧画面，新模式首帧就绪后淡出，绝不露出空舞台
    void beginModeGhost();
    void clearModeGhost();
    bool modeFrameReady();
    void paintModeGhost(QPainter &p);

    // 平滑滚动（小说正文 / 漫画卷轴）
    void smoothScrollTo(double target);
    void stopSmoothScroll();
    void tickSmoothScroll();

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
    void setNovelLineHeight(double value);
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

    ComicSeries m_comic;
    NovelDocument m_novel;

    // ---- 窗口外壳 ----
    QRectF m_cardRect;
    qreal m_rTL = 0, m_rTR = 0, m_rBR = 0, m_rBL = 0;
    QPixmap m_shadow;
    qreal m_shadowDpr = 0;
    QRect m_normalGeometry;
    QRectF m_topBarRect;          // 浮层顶条区域（仅鼠标热区 / 背景，不占布局）
    QRectF m_stageRect;           // 整个卡片都是舞台
    QRectF m_bottomBarRect;       // 浮层底条区域
    QRectF m_panelRect;           // 设置面板（漫画 / 小说各一套内容）
    QRectF m_episodeRect;         // 底部浮层的选集弹层
    QRectF m_tocRect;
    QRectF m_progressRect;        // 视觉上的进度条轨道（高 3px）
    QRectF m_progressHitRect;     // 进度条命中区（高 22px）
    QVector<Hit> m_hits;
    HitKind m_hoverKind = HitKind::None;
    int m_hoverArg = -1;
    HitKind m_pressedKind = HitKind::None;
    int m_pressedArg = -1;

    // ---- 浮层状态 ----
    bool m_chromeVisible = false;
    bool m_chromeHotEdge = false;       // 指针当前是否停在唤出浮层的顶 / 底边缘热区（用于迟滞，避免隐藏后原地又弹出）
    bool m_settingsOpen = false;
    bool m_episodeMenuOpen = false;
    int m_episodeScroll = 0;
    bool m_slackMode = false;
    bool m_jumpOpen = false;
    QString m_jumpBuffer;
    QTimer *m_chromeTimer = nullptr;   // 单次定时：到点自动隐藏浮层
    QTimer *m_clockTimer = nullptr;    // 刷新顶栏时间 / 电量
    QTimer *m_autoTimer = nullptr;     // 自动翻页
    QString m_osdText;
    QTimer *m_osdTimer = nullptr;

    // ---- 鼠标手势 ----
    bool m_draggingSlider = false;
    double m_sliderDragRatio = 0.0;    // 拖动进度条时的目标比例（松手才真正跳页，避免拖动中反复解码卡顿）
    bool m_settingSliderDragging = false; // 正在拖动设置面板里的滑条（缩放 / 页间距 / 亮度 / 对比度 / 字号 / 行距）
    int m_activeSettingSlider = -1;       // 当前拖动的 SettingSlider 枚举值
    bool m_geometryDirtyWhileDrag = false; // 拖动缩放 / 页间距滑条后需要重渲染当前页
    QTimer *m_settingCommitTimer = nullptr; // 滑条拖动停顿后防抖提交，避免每个像素都开一次后台渲染
    QPointF m_mousePos;                // 最近一次鼠标位置（进度条 hover 时用来显示预览气泡）
    bool m_stagePressed = false;
    bool m_stagePanning = false;
    QPointF m_stagePressPos;
    QPointF m_stagePressPan;
    double m_stagePressScrollPanX = 0.0;
    int m_wheelAccum = 0;
    int m_wheelPixelAccum = 0;         // 触控板 / 高精度滚轮累计

    // ---- 翻页过渡动画 ----
    bool m_flipActive = false;
    bool m_flipJumpStyle = false;   // true：跨页大跳（时长稍长）；false：相邻翻页；两者都只做原地交叉淡入，不位移不缩放
    int m_flipFromPage = -1;        // 过渡起始跨页起点（-1 表示没有旧页）
    double m_flipProgress = 0.0;
    QElapsedTimer m_flipClock;
    QTimer *m_flipTimer = nullptr;
    int m_pagedShownStart = -1;     // 画面上当前显示的跨页起点（等待远页载入时保留旧页）
    QTimer *m_waitHintTimer = nullptr;
    bool m_showWaitHint = false;    // 远页渲染较慢时，延迟显示的轻量「载入中」提示
    QTimer *m_spinTimer = nullptr;  // 画面中央载入转圈的 16ms 动画定时器
    QElapsedTimer m_spinClock;

    // ---- 后台漫画页面渲染 ----
    std::shared_ptr<const ComicSeries> m_renderSeries;
    std::shared_ptr<std::atomic_bool> m_cancelFlag; // 关闭窗口时置位：后台任务尽快放弃，不再占用 CPU
    std::shared_ptr<std::atomic<quint64>> m_taskEpoch; // 当前有效渲染 epoch：缩放/布局变化后，旧 epoch 的排队任务直接放弃，不堵塞线程池
    QThreadPool *m_renderPool = nullptr;    // 当前页 / 可见页：2 线程（双页可并行解码）
    QThreadPool *m_preloadPool = nullptr;   // 邻近页预加载：1 线程，绝不挤占前台
    QThreadPool *m_thumbPool = nullptr;     // 进度条缩略图：1 线程
    quint64 m_renderEpoch = 0;              // 仅布局 / 缩放 / 页间距 / 模式变化时递增；旧缓存保留作过渡底图
    QHash<int, SpreadEntry> m_spreadCache;
    QList<int> m_spreadOrder;
    QSet<int> m_pendingSpreadStarts;
    QSet<int> m_pendingPreviewStarts;
    QSet<QString> m_pendingScaledKeys;
    quint64 m_preloadJobId = 0;
    QVector<int> m_preloadSpreads;
    QHash<int, ThumbEntry> m_thumbCache;
    QList<int> m_thumbOrder;
    QSet<int> m_thumbFailedKeys;
    QTimer *m_thumbHoverTimer = nullptr;
    bool m_thumbHoverActive = false;
    int m_thumbWantedKey = -1;
    QVector<int> m_thumbWantedPages;
    int m_thumbInFlightKey = -1;
    quint64 m_thumbSerial = 0;
    // 把旧的 ScaledEntry 留给卷轴模式 / 小说以外不再使用的原图缓存字段已移除，避免误在 GUI 线程解码

    // ---- 平滑滚动 ----
    QTimer *m_scrollTimer = nullptr;
    double m_smoothScrollTarget = 0.0;
    bool m_smoothScrollActive = false;

    // ---- 漫画状态 ----
    ComicMode m_comicMode = ComicMode::Single;
    int m_pageGap = 0;                 // 双页 / 卷轴页间距（逻辑像素）：默认 0，无缝贴合
    int m_readingBrightness = 100;     // 亮度百分比 50~150
    int m_readingContrast = 100;       // 对比度百分比 50~150
    QColor m_stageBgColor = QColor(0x2b, 0x27, 0x23);
    int m_autoTurnSec = 0;             // 自动翻页间隔秒数（0 = 关闭）
    QSet<int> m_adPages;               // 被标为广告页的整本页号
    int m_pageIndex = 0;
    double m_zoom = 1.0;
    QPointF m_pan;
    QSet<int> m_failedPages;
    QVector<ScaledEntry> m_scaledCache;   // 卷轴模式当前宽度下已渲染的页（同样由后台线程生成）
    QHash<int, QSize> m_pageSizes;
    QVector<double> m_scrollHeights;
    QVector<double> m_scrollTops;
    double m_scrollTotalH = 0.0;
    double m_scrollDisplayW = 0.0;
    double m_scrollY = 0.0;            // 卷轴模式（漫画）与小说正文共用的垂直滚动偏移
    double m_scrollPanX = 0.0;
    bool m_scrollMetricsDirty = true;
    QPixmap m_modeGhost;                 // 模式切换前舞台快照（含舞台底色），淡出后释放
    QElapsedTimer m_modeGhostClock;
    QTimer *m_modeGhostTimer = nullptr;
    bool m_modeGhostActive = false;
    bool m_modeGhostReleasing = false;
    bool m_preloadPending = false;
    QList<int> m_preloadQueue;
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
