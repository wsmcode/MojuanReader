#pragma once

#include <QImage>
#include <QWidget>

class QLabel;
class QToolButton;

/**
 * 自定义标题栏（吸顶 + 毛玻璃）：
 *  - 始终浮在窗口最顶部，内容从它下面滚过去（吸顶）
 *  - paintEvent 里先画“内容区模糊快照”，再盖一层半透明纸白蒙层（毛玻璃）
 *  - 标题栏空白区的拖动 / 双击最大化 / 右键系统菜单由 FramelessWindow 的
 *    WM_NCHITTEST -> HTCAPTION 交给 Windows 原生处理
 */
class TitleBar : public QWidget
{
    Q_OBJECT
public:
    static constexpr int kHeight = 38;   // 逻辑像素，会随 DPI 自动缩放

    explicit TitleBar(const QString &title, QWidget *parent = nullptr);

    // 窗口最大化状态变化时切换按钮图标（最大化 <-> 还原）
    void setMaximized(bool maximized);

    // 毛玻璃底图：内容区正处在标题栏下方那一条的模糊快照
    void setBackdrop(const QImage &backdrop);

signals:
    void minimizeRequested();
    void maximizeToggleRequested();
    void closeRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QToolButton *createButton(const QString &glyph, const QString &objectName,
                              const QString &toolTip);

    QLabel *m_title = nullptr;
    QToolButton *m_minBtn = nullptr;
    QToolButton *m_maxBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;
    QImage m_backdrop;
};
