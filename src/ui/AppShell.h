#pragma once

#include <QWidget>

class QScrollArea;
class QStackedWidget;
class QWheelEvent;
class ReadingPage;
class SettingsPage;
class ShelfPage;
class SideBar;
class TopBar;

/**
 * 主界面外壳（第 5 步“主界面骨架”）：
 *
 *  ┌────────┬──────────────────────────────┐
 *  │ 标题栏（毛玻璃，由 FramelessWindow 管）      │ 38px
 *  ├────────┼──────────────────────────────┤
 *  │ 三道杠  │ 顶部工具栏（毛玻璃，TopBar）      │ 46px
 *  │ 阅读   │──────────────────────────────│
 *  │ 书架   │ 页面滚动区（QStackedWidget）      │
 *  │ ...    │   阅读 / 书架 / 设置             │
 *  │ 设置   │                              │
 *  └────────┴──────────────────────────────┘
 *
 *  - 左侧 SideBar 固定 76px 宽
 *  - 右侧页面栈从卡片最顶部开始铺到最底部（高度包含标题栏那 38px），
 *    每页内容顶部自己留出 标题栏 + 工具栏 的空白：滚动时内容会从工具栏和标题栏下面穿过，
 *    由 FramelessWindow 抓取快照做成毛玻璃
 *  - TopBar 浮在页面栈上方（y = 标题栏高度），不放进页面滚动区里
 */
class AppShell : public QWidget
{
    Q_OBJECT
public:
    explicit AppShell(QWidget *parent = nullptr);

    SideBar *sideBar() const { return m_sideBar; }
    TopBar *topBar() const { return m_topBar; }
    QWidget *pageStack() const;          // 供 FramelessWindow 抓工具栏下方的毛玻璃快照

    // 页面切换：0 阅读 / 1 书架 / 2 设置
    void showPage(int index);
    int currentPageIndex() const { return m_currentPage; }

    // 鼠标停在毛玻璃标题栏上滚轮时，把滚动交给当前页面
    void scrollActiveByWheel(QWheelEvent *event);

signals:
    // 当前页面滚动 / 切页 / 尺寸变化时发出：FramelessWindow 收到后刷新标题栏和工具栏的毛玻璃
    void contentScrolled();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void applyStyle();
    void showOverflowMenu(const QPoint &globalPos);

    SideBar *m_sideBar = nullptr;
    TopBar *m_topBar = nullptr;
    QStackedWidget *m_stack = nullptr;
    ReadingPage *m_reading = nullptr;
    ShelfPage *m_shelf = nullptr;
    SettingsPage *m_settings = nullptr;
    int m_currentPage = 0;
};
