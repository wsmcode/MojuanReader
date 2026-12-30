#pragma once

#include <QPixmap>
#include <QPoint>
#include <QWidget>

class QMoveEvent;
class QPaintEvent;
class QScrollArea;
class QVariantAnimation;
class TitleBar;

/**
 * 无边框圆角顶层窗口（含毛玻璃吸顶标题栏）：
 *  - 去掉系统标题栏和边框（FramelessWindowHint），自带自定义标题栏
 *  - 圆角 + 柔和阴影：窗口用分层透明（WA_TranslucentBackground）铺满整个窗口矩形，
 *    自己画一张“圆角纸白卡片”和卡片四周的模糊阴影（Win10 的 DWM 不给分层窗口画投影，
 *    而 SetWindowRgn / setMask 的圆角是锯齿的，所以走自绘）
 *  - 普通状态：卡片四周留 kShadowMargin 的透明阴影边距；最大化时卡片铺满工作区、无圆角；
 *    拖到屏幕边 / 分屏时，贴屏幕的那几边去掉阴影边距（避免露出桌面缝）
 *  - Windows 上用 WM_NCHITTEST 原生命中测试：
 *      标题栏空白区 -> HTCAPTION（系统原生拖动 / 贴边 Aero Snap / 双击最大化 / 右键系统菜单）
 *      卡片四周 8px -> HTLEFT / HTRIGHT / HTTOP / HTBOTTOM / 四个角（系统原生缩放）
 *  - 补回 WS_THICKFRAME 等样式（Aero Snap 需要），并用 WM_NCCALCSIZE 把客户区铺满窗口
 *  - 记录 / 恢复窗口位置大小（适配多显示器与不同 DPI）
 *  - 布局：滚动内容区铺满整个卡片，标题栏浮在最上层（吸顶）；
 *    滚动时抓取标题栏下方的一条内容 -> 模糊 -> 交给标题栏当底图（毛玻璃）
 */
class FramelessWindow : public QWidget
{
    Q_OBJECT
public:
    explicit FramelessWindow(QWidget *parent = nullptr);

    // 内容容器（后续真实页面挂在这里；目前里面是演示用的滚动占位）
    QWidget *contentArea() const;

    // 带动画的最大化 / 还原切换（标题栏最大化按钮、标题栏双击都走这里）
    void toggleMaximizeAnimated();

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void buildUi();
    void applyStyle();
    void syncWindowState();
    void initNativeFrame();
    // 卡片外观：四周透明边距 + 四角圆角半径（可以插值，用来做平滑过渡）
    struct CardStyle {
        qreal left = 0, top = 0, right = 0, bottom = 0;
        qreal rTL = 0, rTR = 0, rBR = 0, rBL = 0;
    };
    static CardStyle lerpStyle(const CardStyle &a, const CardStyle &b, qreal t);
    CardStyle targetStyleFor(const QRect &windowRect, bool zoomed) const;
    void applyCardStyle(const CardStyle &style);   // 按给定外观布局子控件 / 阴影 / 重绘
    void updateCardLayout(bool animate = true);   // 算目标卡片外观，需要时平滑过渡过去
    void startStyleAnim(const CardStyle &target, int durationMs);
    void stopStyleAnim();
    void startMaximizeAnimation();
    void startRestoreAnimation();
    void startGeomAnim(int durationMs);
    void stepGeomAnim(qreal t);
    void finishGeomAnim();
    void rebuildShadow();         // 根据当前卡片生成自绘阴影图
    void beginDragFromMaximized(); // 最大化时按住标题栏拖动：自己还原并把光标留在标题栏上
    void updateTitleBarBackdrop();
    void rememberNormalGeometry();
    QRect defaultGeometry() const;
    void restoreLastGeometry();
    void saveGeometryAndState();
    static bool isVisibleOnSomeScreen(const QRect &rect);

    TitleBar *m_titleBar = nullptr;
    QScrollArea *m_scroll = nullptr;
    QRect m_normalGeometry;      // 最大化之前的“普通状态”位置大小

    // ---- 圆角卡片与阴影 ----
    QRect m_cardRect;            // 可见卡片（纸白区域）在窗口内的矩形
    qreal m_rTL = 0;             // 四个角的圆角半径（逻辑像素）
    qreal m_rTR = 0;
    qreal m_rBR = 0;
    qreal m_rBL = 0;
    QPixmap m_shadow;            // 自绘阴影（和窗口等大，带 dpr）
    qreal m_shadowDpr = 0;       // 上次生成布局时的 DPI 缩放比，用来判断是否需要重算

    // ---- 动效（第 4 步） ----
    CardStyle m_style;           // 当前显示的卡片外观（边距 / 圆角，可处在插值中间态）
    CardStyle m_styleFrom;       // 布局过渡的起点
    CardStyle m_styleTarget;     // 布局过渡的终点
    QVariantAnimation *m_styleAnim = nullptr;   // 贴边 / 状态变化时的边距、圆角过渡
    bool m_layoutInitialized = false;           // 第一次布局直接落位，不要从 0 开始过渡
    bool m_geomAnimating = false;               // 正在做最大化 / 还原的窗口矩形动画
    bool m_geomToMaximized = false;             // 本次窗口动画的目标是不是最大化
    QRect m_geomFromRect;                       // 窗口动画起点矩形
    QRect m_geomToRect;                         // 窗口动画终点矩形
    CardStyle m_geomStyleFrom;                  // 窗口动画起点的卡片外观
    CardStyle m_geomStyleTo;                    // 窗口动画终点的卡片外观
    QVariantAnimation *m_geomAnim = nullptr;    // 窗口几何 + 卡片外观的联合动画

    // ---- 最大化时拖动标题栏的“延迟判断”：先按下，拖出阈值才还原 ----
    bool m_maxDragPending = false;
    QPoint m_maxDragStartPhys;   // 按下时光标的物理屏幕坐标
    QPoint m_maxDragGrab;        // 按下点在标题栏（卡片）里的逻辑偏移
    int m_maxDragCardWidth = 0;  // 最大化时卡片宽度（逻辑像素），用于水平等比缩放
};
