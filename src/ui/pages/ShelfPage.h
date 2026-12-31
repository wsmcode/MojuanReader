#pragma once

#include "data/Models.h"

#include <QList>
#include <QPoint>
#include <QRect>
#include <QScrollArea>
#include <QString>

#include <optional>

class AppSettings;
class Database;
class QBoxLayout;
class QFrame;
class QGraphicsOpacityEffect;
class QLabel;
class QPushButton;
class QSize;
class QVBoxLayout;
class QWidget;

/**
 * “书架”页面（第 8 步接真实数据）：
 *  - 从 BookDao 读真实条目（封面、标题、类型、页数），支持网格 / 列表两种视图
 *  - 排序 / 按类型筛选 / 搜索词变化都走同一个 ShelfQuery，再 reload()
 *  - 点击书卡打开简介页；右键菜单：查看简介 / 开始阅读 / 加入或移出待读 / 在文件夹中显示 / 从书库移除
 *  - 顶部工具栏的“导入”按钮由 AppShell 接文件选择和 ImportQueue，导入完成后调用 reload()
 */
class ShelfPage : public QScrollArea
{
    Q_OBJECT
public:
    enum class ViewMode { Grid, List };
    enum class SidebarDock { Left, Right };

    struct ShelfEntry
    {
        BookSummary summary;
        int pageCount = 0;       // 漫画：章节 word_count 暂存页数
        FileKind fileKind = FileKind::Other;
        QString filePath;
    };

    explicit ShelfPage(Database *database, const QString &libraryRoot, AppSettings *settings,
                       QWidget *parent = nullptr);

    // 书架导航：停靠位置（左 / 右，默认右）与收起成竖条，状态持久化到 AppSettings
    SidebarDock sidebarDock() const { return m_sidebarDock; }
    void setSidebarDock(SidebarDock dock);
    bool sidebarCollapsed() const { return m_sidebarCollapsedFlag; }
    void setSidebarCollapsed(bool collapsed);

    ViewMode viewMode() const { return m_viewMode; }
    void setViewMode(ViewMode mode);

    std::optional<BookType> typeFilter() const { return m_typeFilter; }
    void setTypeFilter(std::optional<BookType> type);

    ShelfQuery::Sort sortMode() const { return m_sortMode; }
    void setSortMode(ShelfQuery::Sort sort);

    // ---- 第 14 步：扩展筛选（标签多选 AND/OR、阅读状态、分类、收藏夹、只看收藏） ----
    QList<qint64> tagFilter() const { return m_tagFilter; }
    bool tagMatchAll() const { return m_tagMatchAll; }
    void setTagFilter(const QList<qint64> &tagIds, bool matchAll);
    void toggleTagFilter(qint64 tagId);
    void clearTagFilter();

    ShelfQuery::ReadState readStateFilter() const { return m_readState; }
    void setReadStateFilter(ShelfQuery::ReadState state);

    qint64 categoryFilter() const { return m_categoryFilter; }
    void setCategoryFilter(qint64 categoryId);

    qint64 favoriteFolderFilter() const { return m_favoriteFolderFilter; }
    void setFavoriteFolderFilter(qint64 folderId);

    bool favoriteOnlyFilter() const { return m_favoriteOnly; }
    void setFavoriteOnlyFilter(bool only);

    bool hasExtraFilters() const;
    void clearExtraFilters();

public slots:
    void reload();
    void reloadKeepingScroll();   // 重建卡片但保留当前滚动位置（从简介页返回时用）
    void setSearchText(const QString &text);

signals:
    void importRequested();
    void messageRequested(const QString &text);
    void bookOpenRequested(qint64 bookId);   // 点击卡片 / 右键“查看简介”时请求打开简介页
    void readRequested(qint64 bookId);       // 右键“开始阅读”时请求打开独立阅读窗口（第 11 步）
    void contentChanged();   // 卡片重建后通知外壳刷新毛玻璃

private:
    QList<ShelfEntry> queryEntries(QString *error) const;
    QWidget *buildGrid(const QList<ShelfEntry> &entries, QWidget *parent);
    QWidget *buildList(const QList<ShelfEntry> &entries, QWidget *parent);
    QWidget *buildEmptyState(int totalBooks, bool failed, const QString &errorText, QWidget *parent);
    QWidget *makeCover(const ShelfEntry &entry, QWidget *parent, const QSize &size) const;

    void openInfo(qint64 bookId);
    void showCardMenu(qint64 bookId, const QPoint &globalPos);
    void revealInFolder(qint64 bookId);
    void removeBookWithConfirm(qint64 bookId);
    const ShelfEntry *findEntry(qint64 bookId) const;

    void refreshSidebar();               // 重建侧栏内容（按停靠方向 / 收起状态选布局）
    void buildSidebarShell();            // 侧栏外壳：拖动柄 + 收起按钮 + 展开内容 / 收起竖条
    void applySidebarDockLayout();       // 按 Left / Right 重排 侧栏 与 卡片区
    void applySidebarGeometry();         // 按停靠 / 收起设置侧栏尺寸
    void refreshCollapsedBar();          // 收起时的一段竖条快捷按钮
    void beginSidebarDockDrag();         // 拖动柄触发：显示停靠预览 + 启动 QDrag
    void showDockZones(bool visible);    // 显示 / 隐藏左右拖动接收区与停靠预览
    void setDockPreviewTarget(SidebarDock dock);  // 拖动悬停时滑动预览到左 / 右
    QRect dockPreviewRect(SidebarDock dock) const;

    Database *m_database = nullptr;
    QString m_libraryRoot;
    AppSettings *m_settings = nullptr;

    ViewMode m_viewMode = ViewMode::Grid;
    std::optional<BookType> m_typeFilter;
    ShelfQuery::Sort m_sortMode = ShelfQuery::Sort::CreatedDesc;
    QString m_searchText;

    // 第 14 步新增的筛选状态（都进 ShelfQuery，不落盘；默认排序/视图由 AppSettings 持久化）
    QList<qint64> m_tagFilter;
    bool m_tagMatchAll = true;
    ShelfQuery::ReadState m_readState = ShelfQuery::ReadState::Any;
    qint64 m_categoryFilter = 0;
    qint64 m_favoriteFolderFilter = 0;
    bool m_favoriteOnly = false;
    int m_minFavoriteLevel = 0;   // 动态分类：最低收藏评分（0 不限）

    QLabel *m_subLabel = nullptr;
    QWidget *m_canvas = nullptr;
    QWidget *m_cardsHost = nullptr;
    QVBoxLayout *m_cardsLayout = nullptr;
    QBoxLayout *m_bodyLayout = nullptr;

    // 书架导航（展开 / 收起竖条，默认停靠右侧）
    SidebarDock m_sidebarDock = SidebarDock::Right;
    bool m_sidebarCollapsedFlag = false;
    QFrame *m_sidebar = nullptr;
    QWidget *m_sidebarExpanded = nullptr;
    QWidget *m_sidebarCollapsed = nullptr;
    QBoxLayout *m_sidebarContentLayout = nullptr;
    QBoxLayout *m_collapsedLayout = nullptr;
    QWidget *m_dockLeftZone = nullptr;
    QWidget *m_dockRightZone = nullptr;
    QWidget *m_dockIndicator = nullptr;          // 拖动时滑动的高亮停靠预览卡
    QGraphicsOpacityEffect *m_dockIndicatorOpacity = nullptr;
    SidebarDock m_dockPreviewTarget = SidebarDock::Right;
    QList<QPushButton *> m_filterChips;
    QList<ShelfEntry> m_entries;
};
