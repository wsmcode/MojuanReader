#pragma once

#include <QList>
#include <QWidget>

class NavButton;

/**
 * 左侧导航栏（宽度固定 76px 的窄栏，把空间留给阅读区）：
 *  - 顶部：三道杠溢出菜单（在标题栏下方）
 *  - 中间：“阅读” / “书架”
 *  - 底部：“设置”
 *  - 选中项：淡赭石底 + 左侧赭石竖条；hover / 选中切换都用 Motion 的短过渡，
 *    只重绘按钮自己这一小块，不会引起整窗重绘
 *  - 顶部 38px 留给毛玻璃标题栏（标题栏浮在导航栏上方）
 */
class SideBar : public QWidget
{
    Q_OBJECT
public:
    static constexpr int kWidth = 76;

    explicit SideBar(QWidget *parent = nullptr);

    // 页面索引：0 阅读 / 1 书架 / 2 设置
    void setCurrentIndex(int index);

signals:
    void pageRequested(int index);
    void menuRequested(const QPoint &globalPos);   // 溢出菜单，由 AppShell 弹出

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    NavButton *m_menuBtn = nullptr;
    NavButton *m_readBtn = nullptr;
    NavButton *m_shelfBtn = nullptr;
    NavButton *m_settingsBtn = nullptr;
    QList<NavButton *> m_navButtons;
};
