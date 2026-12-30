#pragma once

#include <QWidget>

class QMoveEvent;
class QScrollArea;
class TitleBar;

/**
 * 无边框顶层窗口（含毛玻璃吸顶标题栏）：
 *  - 去掉系统标题栏和边框（FramelessWindowHint），自带自定义标题栏
 *  - Windows 上用 WM_NCHITTEST 原生命中测试：
 *      标题栏空白区 -> HTCAPTION（系统原生拖动 / 贴边 Aero Snap / 双击最大化 / 右键系统菜单）
 *      窗口四周 8px -> HTLEFT / HTRIGHT / HTTOP / HTBOTTOM / 四个角（系统原生缩放）
 *  - 补回 WS_THICKFRAME 等样式（Aero Snap 需要），并用 WM_NCCALCSIZE 把客户区铺满窗口
 *  - DWM 系统投影；记录 / 恢复窗口位置大小（适配多显示器与不同 DPI）
 *  - 布局：滚动内容区铺满整个窗口，标题栏浮在最上层（吸顶）；
 *    滚动时抓取标题栏下方的一条内容 -> 模糊 -> 交给标题栏当底图（毛玻璃）
 */
class FramelessWindow : public QWidget
{
    Q_OBJECT
public:
    explicit FramelessWindow(QWidget *parent = nullptr);

    // 内容容器（后续真实页面挂在这里；目前里面是演示用的滚动占位）
    QWidget *contentArea() const;

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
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
    void updateTitleBarBackdrop();
    void rememberNormalGeometry();
    QRect defaultGeometry() const;
    void restoreLastGeometry();
    void saveGeometryAndState();
    static bool isVisibleOnSomeScreen(const QRect &rect);

    TitleBar *m_titleBar = nullptr;
    QScrollArea *m_scroll = nullptr;
    QRect m_normalGeometry;      // 最大化之前的“普通状态”位置大小
    bool m_nativeReady = false;
};
