#pragma once

#include <QImage>
#include <QList>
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

    // 切换页面时更新左侧工具 & 搜索框占位文字：0 阅读 / 1 书架 / 2 设置
    void setPage(int page);

    // 页面内容正处在工具栏下方那一条的模糊快照
    void setBackdrop(const QImage &backdrop);

signals:
    void toolTriggered(const QString &id);
    void searchTextChanged(const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void rebuildTools(int page);
    void toggleSearch();

    QHBoxLayout *m_toolsLayout = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_searchBtn = nullptr;
    QVariantAnimation *m_searchAnim = nullptr;
    QImage m_backdrop;
    int m_page = 0;
};
