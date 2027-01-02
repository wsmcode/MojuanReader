#pragma once

#include "data/Models.h"

#include <QList>
#include <QPoint>
#include <QScrollArea>
#include <QSet>
#include <QString>

#include <optional>

class AppSettings;
class Database;
class QBoxLayout;
class QFrame;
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

    struct ShelfEntry
    {
        BookSummary summary;
        int pageCount = 0;       // 漫画：章节 word_count 暂存页数
        int fileCount = 0;       // 分集数量：>1 时书架卡片按“合集 · N 集”展示，不把页数相加
        FileKind fileKind = FileKind::Other;
        QString filePath;
    };

    // 书架卡片模型：普通书一张卡片；同一分组的多本书合成一张堆叠卡片
    struct ShelfItem
    {
        QList<ShelfEntry> members;
        qint64 groupId = 0;
        QString groupName;
        bool isGroup() const { return groupId > 0 && members.size() > 1; }
    };

    explicit ShelfPage(Database *database, const QString &libraryRoot, AppSettings *settings,
                       QWidget *parent = nullptr);

    // 书架导航固定在右侧，可收起成竖条；收起状态持久化到 AppSettings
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

    qint64 collectionFilter() const { return m_collectionFilter; }
    void setCollectionFilter(qint64 collectionId);

    bool favoriteOnlyFilter() const { return m_favoriteOnly; }
    void setFavoriteOnlyFilter(bool only);

    bool hasExtraFilters() const;
    void clearExtraFilters();

    // ---- 第 14 步 · 智能处理 / 批量编辑 ----
    int visibleEntryCount() const { return m_entries.size(); }   // 当前筛选 / 搜索后的列表数量
    // 简繁转换：直接生效（不弹确认框、不弹菜单），范围是当前筛选 / 搜索后的列表
    // toggleScriptConversion：按一下自动判断当前列表以简/繁为主，直接切换成另一侧
    void convertVisibleTitles(bool toTraditional);
    void toggleScriptConversion();
    // 批量编辑模式：进入后点击卡片改为勾选，用于书架分组（加入收藏夹 / 手动分类）
    bool batchMode() const { return m_batchMode; }
    bool episodeManageMode() const { return m_batchMode && m_episodeMode; }
    void setBatchMode(bool enabled);
    void setEpisodeManageMode(bool enabled);   // 分集管理：合并 / 拆分分集
    void convertSelectedTitles(bool toTraditional);
    void mergeSelectedEpisodes();
    void splitSelectedEpisodes();
    void addSelectedToFavoriteFolder();
    void addSelectedToCategory();
    void addSelectedToCollection();
    // 第 16 步 · 合集：导入完成后把本次成功导入的书按顺序加入指定合集
    void addBooksToCollection(qint64 collectionId, const QList<qint64> &bookIds);
    // 第 21 步快捷键 Alt+W：把当前键盘焦点卡片（没有焦点时取当前书架第一本）加入待读清单
    bool addCurrentToReadingList();

public slots:
    void reload();
    void reloadKeepingScroll();   // 重建卡片但保留当前滚动位置（从简介页返回时用）
    void setSearchText(const QString &text);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

signals:
    void importRequested();
    void messageRequested(const QString &text);
    void bookOpenRequested(qint64 bookId);   // 点击卡片 / 右键“查看简介”时请求打开简介页
    void readRequested(qint64 bookId);       // 右键“开始阅读”时请求打开独立阅读窗口（第 11 步）
    void contentChanged();   // 卡片重建后通知外壳刷新毛玻璃
    void batchModeChanged(bool enabled);

private:
    QList<ShelfEntry> queryEntries(QString *error) const;
    QList<ShelfItem> buildItems(const QList<ShelfEntry> &entries) const;
    QWidget *buildGrid(const QList<ShelfItem> &items, QWidget *parent);
    QWidget *buildList(const QList<ShelfItem> &items, QWidget *parent);
    QWidget *buildGroupHeader(qint64 groupId, QWidget *parent);
    QWidget *buildEmptyState(int totalBooks, bool failed, const QString &errorText, QWidget *parent);
    QWidget *makeCover(const ShelfEntry &entry, QWidget *parent, const QSize &size) const;

    void openInfo(qint64 bookId);
    void showCardMenu(qint64 bookId, const QPoint &globalPos);
    void handleCardDrop(qint64 sourceCardId, qint64 targetCardId);
    qint64 currentGroupOfBook(qint64 bookId) const;
    qint64 chooseGroupDialog(const QList<qint64> &bookIds, const QString &title);
    bool assignBooksToGroup(const QList<qint64> &bookIds, qint64 groupId, QString *error = nullptr);
    void cleanupEmptyGroups();
    void revealInFolder(qint64 bookId);
    void removeBookWithConfirm(qint64 bookId);
    const ShelfEntry *findEntry(qint64 bookId) const;

    void refreshSidebar();               // 重建侧栏内容（展开 / 收起竖条）
    void editCollectionName(qint64 collectionId);
    void deleteCollectionWithConfirm(qint64 collectionId);
    void showGroupCardMenu(qint64 groupId, const QPoint &globalPos);
    void setCollectionFilterInternal(qint64 collectionId);
    void buildSidebarShell();            // 侧栏外壳：标题 + 收起按钮 + 展开内容 / 收起竖条
    void applySidebarLayout();           // 卡片在左、侧栏固定在右
    void applySidebarGeometry();         // 按收起状态设置侧栏宽度
    void refreshCollapsedBar();          // 收起时的一段竖条快捷按钮
    void updateCoverHeights();           // 按当前列宽统一重算网格封面高度（保持默认封面比例）
    void relayoutGridForWidth();         // 第 21 步响应式：按可用宽度在 2~4 列间调整，原地重排卡片不闪烁
    int gridColumnsForWidth(int width) const;
    void convertBooks(const QList<qint64> &bookIds, bool toTraditional);   // 批量简繁核心（直接写库）
    void refreshEntriesInPlace();   // 简繁转换后原地更新卡片标题 / 作者，不销毁重建，避免闪烁
    void toggleBatchSelection(qint64 bookId);
    void selectAllBatch();
    void clearBatchSelection();
    void refreshBatchBar();
    void refreshCardsBatchState();
    void buildBatchBar(QWidget *parent);
    void setActionMode(bool enabled, bool episodeMode);

    Database *m_database = nullptr;
    QString m_libraryRoot;
    AppSettings *m_settings = nullptr;

    ViewMode m_viewMode = ViewMode::Grid;
    int m_gridColumns = 4;   // 第 21 步响应式网格：宽屏 4 列，中屏 3 列，窄屏 2 列
    std::optional<BookType> m_typeFilter = BookType::Comic;   // 漫画 / 小说分开：始终命中其中一栏，没有“全部”
    ShelfQuery::Sort m_sortMode = ShelfQuery::Sort::CreatedDesc;
    QString m_searchText;

    // 第 14 步新增的筛选状态（都进 ShelfQuery，不落盘；默认排序/视图由 AppSettings 持久化）
    QList<qint64> m_tagFilter;
    bool m_tagMatchAll = true;
    ShelfQuery::ReadState m_readState = ShelfQuery::ReadState::Any;
    qint64 m_categoryFilter = 0;
    qint64 m_favoriteFolderFilter = 0;
    qint64 m_collectionFilter = 0;   // 第 16 步：当前查看的合集
    bool m_favoriteOnly = false;
    int m_minFavoriteLevel = 0;   // 动态分类：最低收藏评分（0 不限）

    QLabel *m_subLabel = nullptr;
    QLabel *m_pageTitle = nullptr;
    QPushButton *m_groupBackBtn = nullptr;
    QPushButton *m_groupRenameBtn = nullptr;
    QPushButton *m_groupDissolveBtn = nullptr;
    QWidget *m_canvas = nullptr;
    QWidget *m_cardsHost = nullptr;
    QScrollArea *m_cardsScroll = nullptr;      // 左侧书架独立滚动区（有自己的竖向滚动条）
    QScrollArea *m_sidebarScroll = nullptr;    // 右侧书架导航独立滚动区（不影响左侧宽度与位置）
    QVBoxLayout *m_cardsLayout = nullptr;
    QBoxLayout *m_bodyLayout = nullptr;

    // 书架导航（固定在右侧，可收起成竖条）
    bool m_sidebarCollapsedFlag = false;
    QFrame *m_sidebar = nullptr;
    QWidget *m_sidebarExpanded = nullptr;
    QWidget *m_sidebarCollapsed = nullptr;
    QBoxLayout *m_sidebarContentLayout = nullptr;
    QBoxLayout *m_collapsedLayout = nullptr;
    QList<QPushButton *> m_filterChips;
    QList<ShelfEntry> m_entries;
    QList<ShelfItem> m_items;   // 实际渲染的卡片（分组 = 一张堆叠卡）

    // 批量编辑 / 分集管理（工具栏两个独立入口，共用勾选态）
    bool m_batchMode = false;
    bool m_episodeMode = false;   // true = 分集管理，false = 批量编辑（书架分组）
    QSet<qint64> m_batchSelected;
    QFrame *m_batchBar = nullptr;
    QLabel *m_batchCountLabel = nullptr;
    QLabel *m_batchHintLabel = nullptr;
    QList<QPushButton *> m_batchEditButtons;      // 只在批量编辑模式显示（分组）
    QList<QPushButton *> m_episodeManageButtons;  // 只在分集管理模式显示（合并 / 拆分）
    QList<QPushButton *> m_batchSelectButtons;    // 依赖“列表是否为空”的按钮
};
