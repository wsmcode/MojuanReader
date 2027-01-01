#pragma once

#include <QHash>
#include <QImage>
#include <QList>
#include <QPoint>
#include <QWidget>

class QHBoxLayout;
class QLineEdit;
class QToolButton;
class QVariantAnimation;

/**
 * 顶部工具栏（高 46px，浮在页面滚动区上方，y = 标题栏高度）：
 *  - 左侧：根据当前页面显示不同的常用工具（导入 / 继续阅读 / 网格 / 列表 / 排序 / 筛选 ...）
 *  - 右侧：搜索按钮；点击后搜索框从按钮左侧展开（QPropertyAnimation 只动工具栏这一条小区域）
 *  - 自己画“毛玻璃”底：AppShell 把下面页面内容的模糊快照交给 setBackdrop()，
 *    这里像 TitleBar 一样先画快照、再盖纸白蒙层、最后画底部细线
 *  - 目前所有工具按钮都是骨架占位：只发出 toolTriggered(id)，具体功能后续步骤接
 */
class TopBar : public QWidget
{
    Q_OBJECT
public:
    static constexpr int kHeight = 46;
    static constexpr int kSearchWidth = 210;

    explicit TopBar(QWidget *parent = nullptr);

    // 切换页面时更新左侧工具 & 搜索框占位文字：0 阅读 / 1 书架 / 2 设置 / 3 简介（当前页模式）
    void setPage(int page);

    // 页面内容正处在工具栏下方那一条的模糊快照
    void setBackdrop(const QImage &backdrop);

    // 设置某个工具按钮的选中态（例如书架页的“网格 / 列表”）
    void setToolChecked(const QString &id, bool checked);

    // 某个工具按钮左下角的屏幕坐标（快捷键弹出菜单时复用按钮位置）；找不到返回 QPoint()
    QPoint toolAnchor(const QString &id) const;

    // 快捷键 Ctrl+F：展开搜索框并聚焦（已经展开时直接全选输入框内容）
    void openSearch();

signals:
    // 第二个参数是按钮左下角的屏幕坐标，AppShell 用它弹排序 / 筛选 / 导入菜单
    void toolTriggered(const QString &id, const QPoint &globalPos);
    void searchTextChanged(const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void rebuildTools(int page);
    void toggleSearch();

    QHBoxLayout *m_toolsLayout = nullptr;
    QHash<QString, QToolButton *> m_toolButtons;   // id -> 按钮（用于切换网格 / 列表选中态）
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_searchBtn = nullptr;
    QVariantAnimation *m_searchAnim = nullptr;
    QImage m_backdrop;
    int m_page = 0;
    int m_savedSearchWidth = 0;   // 进入简介页时暂存书架搜索框宽度，回到书架时恢复
};
