#include "FramelessWindow.h"

#include "AppShell.h"
#include "CornerPath.h"
#include "SideBar.h"
#include "Theme.h"
#include "TitleBar.h"
#include "TopBar.h"
#include "app/AppSettings.h"

#include <QCloseEvent>
#include <QColor>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QResizeEvent>
#include <QScreen>
#include <QShowEvent>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include "L10n.h"

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <windowsx.h>
#endif

namespace {

constexpr int kResizeBorder = 8;    // 四周缩放热区厚度（逻辑像素，随 DPI 自动缩放）
constexpr int kCornerRadius = 10;   // 窗口圆角半径（逻辑像素）
constexpr int kShadowMargin = 18;   // 卡片四周留给自绘阴影的透明边距（逻辑像素）

// 纸白底色在 Theme.h（Theme::paper()），这里不再单独定义

// ---------- 毛玻璃（快速模糊） ----------

// 3×3 盒式模糊：只在小图上跑，开销可以忽略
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
                    const QRgb p = row[qBound(0, x + dx, w - 1)];
                    r += qRed(p);
                    g += qGreen(p);
                    b += qBlue(p);
                    a += qAlpha(p);
                }
            }
            out[x] = qRgba(r / 9, g / 9, b / 9, a / 9);
        }
    }
    return dst;
}

/**
 * 把内容快照做成“毛玻璃”：
 * 缩小数倍（丢掉细节）-> 两次 3×3 模糊 -> 平滑放大回原尺寸。
 * 比拿整张图做高斯模糊快得多，滚动时每帧重算也不卡。
 */
QImage frostedFrom(const QPixmap &shot)
{
    if (shot.isNull())
        return QImage();

    // 滚动区自己不再画底色（纸白由 FramelessWindow 的圆角卡片统一画），
    // 所以抓到的快照里空白处是透明的：先垫一层纸白，再做模糊
    QImage img(shot.size(), QImage::Format_ARGB32);
    img.fill(Theme::paper());
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawPixmap(img.rect(), shot);   // 快照带 dpr，按目标矩形铺满
    }

    const qreal dpr = shot.devicePixelRatio() > 0 ? shot.devicePixelRatio() : 1.0;
    // 约 8 个逻辑像素压成 1 个像素，滚动时模糊程度在所有 DPI 下观感一致
    const qreal factor = qMax<qreal>(2.0, 8.0 * dpr);
    const QSize smallSize(qMax(1, qRound(img.width() / factor)),
                          qMax(1, qRound(img.height() / factor)));

    QImage small = img.scaled(smallSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    small = boxBlur3(small);
    small = boxBlur3(small);
    return small.scaled(img.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

} // namespace

FramelessWindow::FramelessWindow(Database *database, AppSettings *settings, const QString &libraryRoot,
                                 QWidget *parent)
    : QWidget(parent)
    , m_database(database)
    , m_settings(settings)
    , m_libraryRoot(libraryRoot)
{
    // 应用级偏好、数据库连接、书库路径都由 main 创建并注入（窗口不拥有它们）
    if (m_settings) {
        Theme::configure(m_settings->theme(), m_settings->accentColor(),
                         m_settings->uiFontSize(), m_settings->privacyMode(),
                         m_settings->highContrast());
    }
    buildUi();
    applyStyle();
    restoreLastGeometry();
    // 在窗口第一次显示之前就改好原生样式（去掉 WS_POPUP、补 WS_THICKFRAME）。
    // 不要等 showEvent 再改：分层透明窗口显示后再 SetWindowPos(SWP_FRAMECHANGED)
    // 会把 Qt 已经写进分层表面的画面清掉，导致窗口看起来全透明
    initNativeFrame();
}

QWidget *FramelessWindow::contentArea() const
{
    return m_shell;
}

void FramelessWindow::buildUi()
{
    // 任务栏 / Alt+Tab 显示的标题；界面上的文字由自定义标题栏负责
    setWindowTitle(L10n::ui(QStringLiteral("墨卷")));
    setObjectName(QStringLiteral("FramelessWindow"));
    // Window：独立顶层窗口；FramelessWindowHint：无系统边框；
    // 其余两个让它在任务栏里拥有正常窗口行为（最小化/最大化/系统菜单快捷键）
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint
                   | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint);
    // 分层透明窗口（Windows 上对应 WS_EX_LAYERED）：窗口矩形本身透明，
    // 圆角纸白卡片和四周阴影都由下面的 paintEvent 自己画，圆角边缘才有抗锯齿
    // （SetWindowRgn / setMask 做出来的圆角是锯齿状的）
    setAttribute(Qt::WA_TranslucentBackground, true);
    // 最小尺寸按“卡片区域 960×600”算，再加上四周阴影边距
    setMinimumSize(960 + 2 * kShadowMargin, 600 + 2 * kShadowMargin);

    // ---------- 内容层：主界面外壳铺满整个卡片（标题栏浮在它上面） ----------
    // AppShell 里包含：左侧导航栏、顶部工具栏（浮在页面栈上方）、三页（阅读 / 书架 / 设置）。
    // 页面滚动区从卡片最顶部就开始铺，内容向上滚时会穿过工具栏和标题栏，被糊成毛玻璃
    m_shell = new AppShell(m_database, m_settings, m_libraryRoot, this);

    // ---------- 标题栏：浮在内容上面（吸顶），本身画毛玻璃 ----------
    m_titleBar = new TitleBar(L10n::ui(QStringLiteral("墨卷")), this);
    m_titleBar->raise();

    connect(m_titleBar, &TitleBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(m_titleBar, &TitleBar::maximizeToggleRequested, this, [this] {
        if (isMaximized() || isFullScreen())
            showNormal();
        else
            showMaximized();
    });
    connect(m_titleBar, &TitleBar::closeRequested, this, &QWidget::close);

    // 页面滚动 / 切页 / 窗口尺寸变化时，刷新标题栏和工具栏的毛玻璃底图
    connect(m_shell, &AppShell::contentScrolled, this, &FramelessWindow::updateTitleBarBackdrop);

    // 主题 / 强调色 / 字号 / 隐私模式改变：立即重算所有 QSS 与自绘控件配色，不重启窗口
    if (m_settings) {
        connect(m_settings, &AppSettings::changed, this, [this](const QString &key) {
            if (!key.isEmpty()
                && !key.startsWith(QLatin1String("appearance/"))
                && key != QLatin1String("privacy/mode")
                && key != QLatin1String("accessibility/highContrast"))
                return;
            Theme::configure(m_settings->theme(), m_settings->accentColor(),
                             m_settings->uiFontSize(), m_settings->privacyMode(),
                             m_settings->highContrast());
            applyStyle();
            if (m_shell)
                m_shell->refreshAppearance();
            Theme::refreshStyles(this);
            if (key == QLatin1String("privacy/mode") && m_shell)
                m_shell->reloadForPrivacy();
            update();
            if (m_titleBar)
                m_titleBar->update();
            if (auto *top = m_shell ? m_shell->topBar() : nullptr)
                top->update();
            if (auto *side = m_shell ? m_shell->sideBar() : nullptr)
                side->update();
            // 标题栏与工具栏的毛玻璃底图来自旧主题快照，样式刷新后下一轮事件循环重抓
            QTimer::singleShot(0, this, &FramelessWindow::updateTitleBarBackdrop);
            QTimer::singleShot(40, this, &FramelessWindow::updateTitleBarBackdrop);
        });
    }
}

void FramelessWindow::applyStyle()
{
    // 注意：窗口自己的背景不在这里写——FramelessWindow 重写了 paintEvent，
    // 负责画“圆角纸白卡片 + 自绘阴影”。这里只放全局滚动条和标题栏文字；
    // 主界面骨架（导航 / 工具栏 / 页面）的样式在 AppShell::applyStyle() 里
    Theme::setStyle(this, QStringLiteral(R"QSS(
/* 细滚动条（所有页面共用） */
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical {
    background: rgba(28, 26, 21, 0.22);
    border-radius: 4px;
    min-height: 40px;
    margin: 2px;
}
QScrollBar::handle:vertical:hover { background: rgba(28, 26, 21, 0.38); }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }

/* 标题栏文字；三个窗口按钮的背景颜色过渡由 WinButton 自己绘制 */
#TitleText { color: #1c1a15; font-size: 13px; font-weight: bold; background: transparent; }
)QSS"));
}

void FramelessWindow::syncWindowState()
{
    if (!m_titleBar)
        return;
    m_titleBar->setMaximized(isMaximized());
}

void FramelessWindow::updateTitleBarBackdrop()
{
    if (!m_titleBar || !m_shell || !m_titleBar->isVisible())
        return;

    // 1) 标题栏毛玻璃：抓取外壳顶端那一条（左侧导航栏 + 右侧页面滚动区的最上面 38px）
    const QRect titleStrip(m_titleBar->x() - m_shell->x(), m_titleBar->y() - m_shell->y(),
                           m_titleBar->width(), m_titleBar->height());
    m_titleBar->setBackdrop(frostedFrom(m_shell->grab(titleStrip)));

    // 2) 顶部工具栏毛玻璃：抓页面栈里正处在工具栏下方的那一条
    //    （工具栏是页面栈的兄弟控件，直接抓页面栈不会把工具栏自己抓进去）
    TopBar *topBar = m_shell->topBar();
    QWidget *stack = m_shell->pageStack();
    if (topBar && stack && topBar->isVisible() && stack->width() > 0) {
        const QRect barStrip(topBar->x() - stack->x(), topBar->y() - stack->y(),
                             topBar->width(), topBar->height());
        topBar->setBackdrop(frostedFrom(stack->grab(barStrip)));
    }
}

void FramelessWindow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    if (m_cardRect.isEmpty())
        return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // 1) 自绘的柔和投影（分层透明窗口在 Win10 上没有 DWM 系统投影）
    if (!m_shadow.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawPixmap(rect(), m_shadow);   // 阴影存的是低分辨率小图，这里平滑放大铺满窗口
    }

    // 2) 圆角纸白卡片（透明边距处不画，露出桌面）
    p.fillPath(roundedPath(QRectF(m_cardRect), m_rTL, m_rTR, m_rBR, m_rBL), Theme::paper());
}

void FramelessWindow::updateCardLayout()
{
    const qreal dpr = devicePixelRatioF();
    const bool zoomed = isMaximized() || isFullScreen();

    // 默认四周都留阴影边距；最大化时铺满整屏；贴着屏幕边（拖到边缘 / 分屏）的那一边也不留，
    // 否则透明边距会在屏幕边缘露出一条桌面缝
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

    const QRect card(left, top, width() - left - right, height() - top - bottom);
    const qreal r = zoomed ? 0.0 : qreal(kCornerRadius);
    // 角的两条邻边只要有一条贴了屏幕边，这个角就不做圆角
    const qreal rTL = (left > 0 && top > 0) ? r : 0.0;
    const qreal rTR = (right > 0 && top > 0) ? r : 0.0;
    const qreal rBR = (right > 0 && bottom > 0) ? r : 0.0;
    const qreal rBL = (left > 0 && bottom > 0) ? r : 0.0;

    // 窗口只是在桌面中间移动时，卡片不会变：直接返回，避免每次 moveEvent 都重算阴影
    if (card == m_cardRect && rTL == m_rTL && rTR == m_rTR && rBR == m_rBR && rBL == m_rBL
        && m_shadowDpr == dpr)
        return;

    m_cardRect = card;
    m_rTL = rTL;
    m_rTR = rTR;
    m_rBR = rBR;
    m_rBL = rBL;

    // 内容层铺满整个卡片；标题栏吸顶在卡片顶部
    if (m_shell)
        m_shell->setGeometry(m_cardRect);
    if (m_titleBar) {
        m_titleBar->setGeometry(m_cardRect.left(), m_cardRect.top(),
                                m_cardRect.width(), TitleBar::kHeight);
        m_titleBar->setCornerRadii(m_rTL, m_rTR);   // 标题栏自己裁掉上面两个圆角
        m_titleBar->raise();
    }

    rebuildShadow();
    m_shadowDpr = dpr;
    update();                    // 重绘卡片和阴影
    updateTitleBarBackdrop();    // 标题栏宽度 / 位置变了，毛玻璃快照要重抓
}

void FramelessWindow::beginDragFromMaximized()
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(winId());

    // 1) 还原成普通窗口，并把卡片布局立刻算到还原后的位置大小（拖动必须跟手，不做过渡）
    setWindowState(windowState() & ~(Qt::WindowMaximized | Qt::WindowFullScreen));
    setGeometry(m_normalGeometry.isValid() ? m_normalGeometry : defaultGeometry());
    updateCardLayout();

    const QPoint cur = QCursor::pos();   // 逻辑坐标

    auto placeForCursor = [&](const QPoint &cur) {
        // 让光标落在“可见标题栏”的同一相对位置：
        // 竖直保持原来的像素偏移（标题栏高度不变，光标不会跳），
        // 水平按卡片宽度等比缩放（和系统比例算法一致，只是按可见卡片算，不含阴影边距）
        const qreal relX = m_maxDragCardWidth > 0
                ? qreal(m_maxDragGrab.x()) / m_maxDragCardWidth : 0.0;
        QPoint windowPos(cur.x() - qRound(relX * m_cardRect.width()) - m_cardRect.left(),
                         cur.y() - m_maxDragGrab.y() - m_cardRect.top());

        // 别把“可见卡片”拖出工作区（透明阴影边距临时伸到屏幕外没关系）
        if (const QScreen *scr = screen()) {
            const QRect avail = scr->availableGeometry();
            const int loX = avail.left() - m_cardRect.left();
            const int hiX = avail.right() - m_cardRect.width() + 1 - m_cardRect.left();
            const int loY = avail.top() - m_cardRect.top();
            const int hiY = avail.bottom() - m_cardRect.height() + 1 - m_cardRect.top();
            if (loX <= hiX)
                windowPos.setX(qBound(loX, windowPos.x(), hiX));
            if (loY <= hiY)
                windowPos.setY(qBound(loY, windowPos.y(), hiY));

            // 避开“贴边判定带”：updateCardLayout 会把贴屏幕边那一侧的阴影边距收掉。
            // 还原瞬间窗口若正好压在判定带上，卡片会被再挪 18px、光标又对不上；
            // 轻轻推到判定带外侧 2px（只是透明边距探出屏幕）布局就保持稳定
            if (qAbs(windowPos.x() - avail.left()) <= 1)
                windowPos.setX(avail.left() - 2);
            if (qAbs(windowPos.y() - avail.top()) <= 1)
                windowPos.setY(avail.top() - 2);
            if (qAbs(windowPos.x() + width() - 1 - avail.right()) <= 1)
                windowPos.setX(avail.right() + 2 - width() + 1);
            if (qAbs(windowPos.y() + height() - 1 - avail.bottom()) <= 1)
                windowPos.setY(avail.bottom() + 2 - height() + 1);
        }
        move(windowPos);
    };

    placeForCursor(cur);

    // 4) 交回系统原生移动循环：后续跟手拖动 + 拖到屏幕边 Aero Snap 都由系统接管。
    //    原生循环会以“队列里最早的那条鼠标移动消息”为锚点，所以先清掉旧的鼠标移动消息，
    //    再按最新光标位置补正一次窗口位置，这样循环接管时光标仍在标题栏同一位置
    MSG m;
    while (PeekMessageW(&m, nullptr, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE)) {}
    while (PeekMessageW(&m, nullptr, WM_NCMOUSEMOVE, WM_NCMOUSEMOVE, PM_REMOVE)) {}
    const QPoint cur2 = QCursor::pos();
    if (cur2 != cur)
        placeForCursor(cur2);

    POINT pt;
    GetCursorPos(&pt);
    ReleaseCapture();
    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y));
#endif
}

void FramelessWindow::rebuildShadow()
{
    if (m_cardRect == rect()) {
        // 最大化 / 铺满整个窗口时不需要阴影
        m_shadow = QPixmap();
        return;
    }

    const qreal dpr = devicePixelRatioF();

    // 阴影直接画在低分辨率小图上（约缩小 1/(5*dpr)），模糊完就存小图，
    // 由 paintEvent 平滑缩放铺回窗口。
    // 之前每帧都生成整窗大小的图、再缩回整窗大小，动画时一帧要 40ms+，所以看起来一卡一卡；
    // 现在小图只有几百×一两百像素，重建一次不到 1ms。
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
        p.setBrush(QColor(28, 22, 12, 135));   // 带一点暖调的墨色
        p.scale(scale, scale);
        p.drawPath(roundedPath(QRectF(m_cardRect).translated(0.0, 2.0),
                               m_rTL, m_rTR, m_rBR, m_rBL));
    }

    img = boxBlur3(img);
    img = boxBlur3(img);
    img = boxBlur3(img);

    m_shadow = QPixmap::fromImage(img);
    m_shadow.setDevicePixelRatio(1.0);
}

bool FramelessWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        MSG *msg = static_cast<MSG *>(message);

        // 让客户区覆盖整个窗口（去掉 WS_THICKFRAME 带来的非客户区边框）。
        // 实测本窗口（无 WS_CAPTION）最大化时窗口矩形正好等于屏幕可用区域，
        // 不需要像带系统标题栏的窗口那样再往里缩一圈
        if (msg->message == WM_NCCALCSIZE && msg->wParam) {
            *result = 0;
            return true;
        }

        // ---------- 最大化时按住标题栏：自己处理“还原 + 拖动” ----------
        // 不交给系统默认处理：系统按“窗口矩形”算还原位置，而我们的窗口矩形四周有 18px
        // 透明阴影边距，可见标题栏比窗口矩形低一截，系统会把光标算到标题栏上面去
        // （看起来就是：一拖，窗口变成普通大小，鼠标却往上跳了一截）。
        // 做法：按下时先只记住位置并捕获鼠标；真拖出阈值后，自己还原窗口、
        // 把光标留在可见标题栏的同一位置，再把拖动交回系统原生移动循环（保留 Aero Snap）。
        if (m_maxDragPending) {
            if (msg->message == WM_MOUSEMOVE) {
                POINT pt;
                GetCursorPos(&pt);
                const QPoint d = QPoint(pt.x, pt.y) - m_maxDragStartPhys;
                if (qAbs(d.x()) > GetSystemMetrics(SM_CXDRAG)
                    || qAbs(d.y()) > GetSystemMetrics(SM_CYDRAG)) {
                    m_maxDragPending = false;
                    ReleaseCapture();
                    beginDragFromMaximized();
                    *result = 0;
                    return true;
                }
                return true;   // 还没拖出阈值：吞掉移动消息
            }
            if (msg->message == WM_LBUTTONUP || msg->message == WM_NCLBUTTONUP) {
                // 只是点了一下标题栏，没拖动：不还原
                m_maxDragPending = false;
                ReleaseCapture();
                *result = 0;
                return true;
            }
            if (msg->message == WM_CAPTURECHANGED) {
                m_maxDragPending = false;   // 鼠标捕获被抢走（比如切了窗口），放弃这次等待
            }
        }

        if (msg->message == WM_NCLBUTTONDOWN && msg->wParam == HTCAPTION
            && isMaximized() && m_titleBar) {
            POINT pt;
            GetCursorPos(&pt);
            m_maxDragPending = true;
            m_maxDragStartPhys = QPoint(pt.x, pt.y);
            m_maxDragGrab = QCursor::pos() - mapToGlobal(m_cardRect.topLeft());
            m_maxDragCardWidth = m_cardRect.width();
            SetCapture(msg->hwnd);
            *result = 0;
            return true;
        }

        if (msg->message == WM_NCHITTEST && m_titleBar) {
            // lParam 是物理屏幕坐标（可能是负值，所以用 GET_X_LPARAM）
            const QPoint phys(GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam));

            // 客户端区左上角在屏幕上的物理坐标：local = 鼠标 - 原点，全部用物理像素算
            POINT origin{0, 0};
            ClientToScreen(msg->hwnd, &origin);
            const QPoint localPhys(phys.x() - origin.x, phys.y() - origin.y);

            const qreal dpr = devicePixelRatioF();   // 本机 110 DPI -> 1.1458

            // 1) 四周 8px 缩放热区（最大化 / 全屏时没有边框可拉）。
            //    热区以“看得见的卡片边缘”为准：卡片外侧的阴影边也算，卡片内侧 8px 也算，
            //    这样鼠标移到看得见的窗口边缘附近就能拉，不会被透明边距挡住
            if (!isMaximized() && !isFullScreen()) {
                const int t = qRound(kResizeBorder * dpr);
                const int cl = qRound(m_cardRect.left() * dpr);
                const int ct = qRound(m_cardRect.top() * dpr);
                const int cr = qRound((m_cardRect.left() + m_cardRect.width()) * dpr);
                const int cb = qRound((m_cardRect.top() + m_cardRect.height()) * dpr);
                const bool left = localPhys.x() < cl + t;
                const bool right = localPhys.x() >= cr - t;
                const bool top = localPhys.y() < ct + t;
                const bool bottom = localPhys.y() >= cb - t;

                if (left || right || top || bottom) {
                    if (left && top)          *result = HTTOPLEFT;
                    else if (right && top)    *result = HTTOPRIGHT;
                    else if (left && bottom)  *result = HTBOTTOMLEFT;
                    else if (right && bottom) *result = HTBOTTOMRIGHT;
                    else if (left)            *result = HTLEFT;
                    else if (right)           *result = HTRIGHT;
                    else if (top)             *result = HTTOP;
                    else                      *result = HTBOTTOM;
                    return true;
                }
            }

            // 2) 标题栏空白区 -> 系统标题栏（原生拖动、贴边、双击、右键菜单）
            const QPointF localLogical(localPhys.x() / dpr, localPhys.y() / dpr);
            const QPoint tbPos = m_titleBar->mapFrom(this, localLogical.toPoint());
            if (m_titleBar->rect().contains(tbPos)) {
                // 标题栏上的按钮仍然是普通客户区，交给 Qt 处理点击
                QWidget *child = m_titleBar->childAt(tbPos);
                if (!qobject_cast<QToolButton *>(child)) {
                    *result = HTCAPTION;
                    return true;
                }
            }
        }
    }
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

void FramelessWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::WindowStateChange) {
        syncWindowState();
        updateCardLayout();   // 最大值/还原：卡片边距和圆角平滑收敛到目标（或立即落位）
    }
    QWidget::changeEvent(event);
}

void FramelessWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateCardLayout();   // 重算卡片矩形 / 圆角 / 阴影 / 子控件位置
    rememberNormalGeometry();
}

void FramelessWindow::moveEvent(QMoveEvent *event)
{
    QWidget::moveEvent(event);
    updateCardLayout();   // 窗口贴到屏幕边时，边距和圆角平滑收敛
    rememberNormalGeometry();
}

void FramelessWindow::rememberNormalGeometry()
{
    // 只在“普通状态”记录位置大小；最大化 / 全屏时保留最大化之前的矩形
    if (isVisible() && !isMaximized() && !isFullScreen())
        m_normalGeometry = geometry();
}

void FramelessWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    syncWindowState();
    updateCardLayout();
    // 等第一轮布局（以及“启动即最大化”这类窗口状态）稳定后，再校正一次布局和毛玻璃底图
    QTimer::singleShot(0, this, [this] {
        updateCardLayout();
        updateTitleBarBackdrop();
    });
}

void FramelessWindow::wheelEvent(QWheelEvent *event)
{
    // 鼠标停在毛玻璃标题栏上滚轮时，把滚动交给当前页面的滚动区
    if (m_shell) {
        m_shell->scrollActiveByWheel(event);
        return;
    }
    QWidget::wheelEvent(event);
}

void FramelessWindow::initNativeFrame()
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(winId());

    // Qt 的无边框窗口默认样式是 WS_POPUP，Windows 不会给它 Aero Snap。
    // 改成普通重叠窗口样式（去掉 WS_POPUP，补上 WS_THICKFRAME / 最大最小化 / 系统菜单），
    // 让系统把它当成“可贴靠的普通窗口”：拖到屏幕边缘自动分屏、拖到顶部最大化。
    // 标题栏和边框由上面的 WM_NCCALCSIZE / WM_NCHITTEST 接管，所以不会冒出原装标题栏。
    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style &= ~WS_POPUP;
    style |= WS_OVERLAPPED | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU;
    SetWindowLongPtr(hwnd, GWL_STYLE, style);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    // 注意：这里不再用 DwmExtendFrameIntoClientArea 让系统画投影。
    // 圆角需要窗口是“分层透明窗口”（WA_TranslucentBackground），而 Win10 不会给
    // 分层窗口画 DWM 投影，所以投影改由 paintEvent + rebuildShadow() 自绘（见上面）。
    // （Win11 可以用 DwmSetWindowAttribute 的 DWMWA_WINDOW_CORNER_PREFERENCE 做原生圆角，
    //   但本机是 Win10，为了两个系统效果一致，这里统一走自绘圆角 + 自绘阴影。）
#endif
}

void FramelessWindow::closeEvent(QCloseEvent *event)
{
    saveGeometryAndState();
    // 第 11 步：独立阅读窗口是主窗口之外的顶层窗口，不随主窗口关闭自动消失；
    // 这里先把它们全部关掉（各自会写盘），否则关掉主窗口后进程还留在后台。
    if (m_shell)
        m_shell->closeAllReaders();
    QWidget::closeEvent(event);
}

QRect FramelessWindow::defaultGeometry() const
{
    // 以主屏可用区域（扣掉任务栏）为基准：占 88%，限制在 1280×860 以内，居中
    const QScreen *screen = QGuiApplication::primaryScreen();
    const QRect avail = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 800);

    int w = qBound(960, static_cast<int>(avail.width() * 0.88), 1280);
    int h = qBound(600, static_cast<int>(avail.height() * 0.88), 860);
    w = qMin(w, avail.width());
    h = qMin(h, avail.height());

    QRect rect(0, 0, w, h);
    rect.moveCenter(avail.center());
    return rect;
}

bool FramelessWindow::isVisibleOnSomeScreen(const QRect &rect)
{
    // 至少要有标题栏的一小块露在某个屏幕里，否则视为无效位置（比如拔掉了副屏）
    for (const QScreen *screen : QGuiApplication::screens()) {
        const QRect overlap = screen->availableGeometry().intersected(rect);
        if (overlap.width() >= 160 && overlap.height() >= 32)
            return true;
    }
    return false;
}

void FramelessWindow::restoreLastGeometry()
{
    // 自己存逻辑坐标矩形（整数），不走 saveGeometry：
    // 我们改过窗口原生样式（WS_THICKFRAME），QWidget::restoreGeometry 会按系统边框
    // 做补偿，导致位置偏移；直接记 rect 才和关闭时的位置一模一样
    const QRect saved = m_settings->windowGeometry();

    if (saved.isValid() && isVisibleOnSomeScreen(saved))
        setGeometry(saved);
    else
        setGeometry(defaultGeometry());

    m_normalGeometry = geometry();

    if (m_settings->windowMaximized())
        setWindowState(windowState() | Qt::WindowMaximized);
}

void FramelessWindow::saveGeometryAndState()
{
    m_settings->setWindowGeometry(m_normalGeometry);
    m_settings->setWindowMaximized(isMaximized());
}
