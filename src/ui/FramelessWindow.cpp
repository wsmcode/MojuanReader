#include "FramelessWindow.h"

#include "DemoContent.h"
#include "TitleBar.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMoveEvent>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>

#ifdef Q_OS_WIN
#  include <dwmapi.h>
#  include <windows.h>
#  include <windowsx.h>
#endif

namespace {

constexpr int kResizeBorder = 8;   // 四周缩放热区厚度（逻辑像素，随 DPI 自动缩放）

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
    QImage img = shot.toImage().convertToFormat(QImage::Format_ARGB32);
    if (img.isNull())
        return img;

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

FramelessWindow::FramelessWindow(QWidget *parent)
    : QWidget(parent)
{
    buildUi();
    applyStyle();
    restoreLastGeometry();
}

QWidget *FramelessWindow::contentArea() const
{
    return m_scroll;
}

void FramelessWindow::buildUi()
{
    // 任务栏 / Alt+Tab 显示的标题；界面上的文字由自定义标题栏负责
    setWindowTitle(QStringLiteral("墨卷"));
    setObjectName(QStringLiteral("FramelessWindow"));
    // Window：独立顶层窗口；FramelessWindowHint：无系统边框；
    // 其余两个让它在任务栏里拥有正常窗口行为（最小化/最大化/系统菜单快捷键）
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint
                   | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint);
    setAttribute(Qt::WA_StyledBackground, true);
    setMinimumSize(960, 600);

    // ---------- 内容层：滚动区铺满整个窗口（包括标题栏下方） ----------
    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("ContentScroll"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->viewport()->setAutoFillBackground(false);
    m_scroll->viewport()->setStyleSheet(QStringLiteral("background: #f1efe8;"));
    m_scroll->setWidget(new DemoContent(m_scroll));   // 演示用滚动占位

    // ---------- 标题栏：浮在内容上面（吸顶），本身画毛玻璃 ----------
    m_titleBar = new TitleBar(QStringLiteral("墨卷"), this);
    m_titleBar->raise();

    connect(m_titleBar, &TitleBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(m_titleBar, &TitleBar::maximizeToggleRequested, this, [this] {
        if (isMaximized() || isFullScreen())
            showNormal();
        else
            showMaximized();
    });
    connect(m_titleBar, &TitleBar::closeRequested, this, &QWidget::close);

    // 内容滚动时，同步刷新标题栏的毛玻璃底图
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged,
            this, [this] { updateTitleBarBackdrop(); });
}

void FramelessWindow::applyStyle()
{
    setStyleSheet(QStringLiteral(R"QSS(
#FramelessWindow { background: #f1efe8; }
#ContentScroll { border: none; background: #f1efe8; }
#ContentCanvas { background: #f1efe8; }

/* 细滚动条 */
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

/* 标题栏文字与三个窗口按钮 */
#TitleText { color: #1c1a15; font-size: 13px; font-weight: bold; background: transparent; }
#BtnMin, #BtnMax, #BtnClose {
    border: none;
    background: transparent;
    color: #1c1a15;
    font-family: "Segoe MDL2 Assets";
    font-size: 10px;
    padding: 0;
}
#BtnMin:hover, #BtnMax:hover { background: rgba(28, 26, 21, 0.08); }
#BtnMin:pressed, #BtnMax:pressed { background: rgba(28, 26, 21, 0.16); }
#BtnClose:hover { background: #e81123; color: #ffffff; }
#BtnClose:pressed { background: #f1707a; color: #ffffff; }

/* 演示占位内容 */
#DemoTip { color: #8c8578; font-size: 12px; background: transparent; }
#DemoCard { background: #fbfaf6; border: 1px solid #e1dcd0; border-radius: 6px; }
#DemoTitle { color: #1c1a15; font-size: 14px; font-weight: bold; background: transparent; }
#DemoMeta { color: #8c8578; font-size: 11px; background: transparent; }
#DemoLine { background: #d5cfc1; border-radius: 4px; }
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
    if (!m_titleBar || !m_scroll || !m_titleBar->isVisible())
        return;

    // 抓取内容区里正处在标题栏下方的那一条（逻辑坐标，大小与标题栏相同）
    const QRect strip(0, 0, m_titleBar->width(), m_titleBar->height());
    const QPixmap shot = m_scroll->grab(strip);
    m_titleBar->setBackdrop(frostedFrom(shot));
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

        if (msg->message == WM_NCHITTEST && m_titleBar) {
            // lParam 是物理屏幕坐标（可能是负值，所以用 GET_X_LPARAM）
            const QPoint phys(GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam));

            // 客户端区左上角在屏幕上的物理坐标：local = 鼠标 - 原点，全部用物理像素算
            POINT origin{0, 0};
            ClientToScreen(msg->hwnd, &origin);
            const QPoint localPhys(phys.x() - origin.x, phys.y() - origin.y);

            const qreal dpr = devicePixelRatioF();   // 本机 110 DPI -> 1.1458
            const int w = qRound(width() * dpr);
            const int h = qRound(height() * dpr);

            // 1) 四周 8px 缩放热区（最大化 / 全屏时没有边框可拉）
            if (!isMaximized() && !isFullScreen()) {
                const int t = qRound(kResizeBorder * dpr);
                const bool left = localPhys.x() < t;
                const bool right = localPhys.x() >= w - t;
                const bool top = localPhys.y() < t;
                const bool bottom = localPhys.y() >= h - t;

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
    if (event->type() == QEvent::WindowStateChange)
        syncWindowState();
    QWidget::changeEvent(event);
}

void FramelessWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);

    // 内容层铺满整个窗口；标题栏吸顶浮在最上面
    if (m_scroll)
        m_scroll->setGeometry(rect());
    if (m_titleBar) {
        m_titleBar->setGeometry(0, 0, width(), TitleBar::kHeight);
        m_titleBar->raise();
    }
    rememberNormalGeometry();
    updateTitleBarBackdrop();
}

void FramelessWindow::moveEvent(QMoveEvent *event)
{
    QWidget::moveEvent(event);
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
    if (!m_nativeReady) {
        m_nativeReady = true;
        initNativeFrame();
        syncWindowState();
        // 等第一轮布局完成后，再抓一次毛玻璃底图
        QTimer::singleShot(0, this, [this] { updateTitleBarBackdrop(); });
    }
}

void FramelessWindow::wheelEvent(QWheelEvent *event)
{
    // 鼠标停在毛玻璃标题栏上滚轮时，把滚动交给下面的内容区
    if (m_scroll) {
        QCoreApplication::sendEvent(m_scroll->viewport(), event);
        event->accept();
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

    // 让 DWM 为无边框窗口绘制系统投影（窗口四周的柔和阴影）
    const MARGINS margins{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    // 强制打开非客户区渲染，保证投影稳定出现
    const DWMNCRENDERINGPOLICY policy = DWMNCRP_ENABLED;
    DwmSetWindowAttribute(hwnd, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
#endif
}

void FramelessWindow::closeEvent(QCloseEvent *event)
{
    saveGeometryAndState();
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
    QSettings settings;
    const QRect saved = settings.value(QStringLiteral("window/geometry")).toRect();

    if (saved.isValid() && isVisibleOnSomeScreen(saved))
        setGeometry(saved);
    else
        setGeometry(defaultGeometry());

    m_normalGeometry = geometry();

    if (settings.value(QStringLiteral("window/maximized"), false).toBool())
        setWindowState(windowState() | Qt::WindowMaximized);
}

void FramelessWindow::saveGeometryAndState()
{
    QSettings settings;
    settings.setValue(QStringLiteral("window/geometry"), m_normalGeometry);
    settings.setValue(QStringLiteral("window/maximized"), isMaximized());
}
