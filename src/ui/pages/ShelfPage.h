#pragma once

#include "data/Models.h"

#include <QList>
#include <QPoint>
#include <QScrollArea>
#include <QString>

#include <optional>

class Database;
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
        FileKind fileKind = FileKind::Other;
        QString filePath;
    };

    explicit ShelfPage(Database *database, const QString &libraryRoot, QWidget *parent = nullptr);

    ViewMode viewMode() const { return m_viewMode; }
    void setViewMode(ViewMode mode);

    std::optional<BookType> typeFilter() const { return m_typeFilter; }
    void setTypeFilter(std::optional<BookType> type);

    ShelfQuery::Sort sortMode() const { return m_sortMode; }
    void setSortMode(ShelfQuery::Sort sort);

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

    Database *m_database = nullptr;
    QString m_libraryRoot;

    ViewMode m_viewMode = ViewMode::Grid;
    std::optional<BookType> m_typeFilter;
    ShelfQuery::Sort m_sortMode = ShelfQuery::Sort::CreatedDesc;
    QString m_searchText;

    QLabel *m_subLabel = nullptr;
    QWidget *m_cardsHost = nullptr;
    QVBoxLayout *m_cardsLayout = nullptr;
    QList<QPushButton *> m_filterChips;
    QList<ShelfEntry> m_entries;
};
