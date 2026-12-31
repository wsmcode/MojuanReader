#pragma once

#include "data/Models.h"

#include <QList>
#include <QScrollArea>

#include <optional>

class CoverPlaceholder;
class Database;
class QLabel;
class QLayout;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QWidget;

/**
 * “简介”页面（第 9 步：当前页模式）：
 *  - 从 BookDao 读真实条目，展示封面、标题、作者、类型、文件信息、页数等信息
 *  - 基本信息编辑：标题 / 作者 / 简介，点「保存修改」写回数据库；有改动时保存按钮才可用
 *  - 收藏与评分：1~5 颗星写回 books.favorite_level（0 表示未收藏），再次点击同一颗可清除
 *  - 标签：读取 book_tags，支持输入标签名回车添加、点标签上的 × 移除
 *  - 「开始阅读」按钮先提示阅读窗口将在第 10 / 11 步接入；「在文件夹中显示」沿用书架的打开方式
 *  - 顶部工具栏的「返回书架」由 AppShell 负责切换，返回时保留书架的筛选 / 排序 / 搜索 / 滚动位置
 */
class BookDetailPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit BookDetailPage(Database *database, QWidget *parent = nullptr);

    // 载入指定条目；找不到或数据库不可用时返回 false 并发出 messageRequested
    bool loadBook(qint64 bookId);
    qint64 bookId() const { return m_bookId; }

signals:
    void backRequested();
    void messageRequested(const QString &text);
    void bookChanged(qint64 bookId);   // 保存修改 / 收藏评分 / 标签变化后发出

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void populateFromBook();
    void refreshHeader();
    void refreshTags();
    void refreshStars();
    void refreshFileInfo();
    void updateDirtyState();
    void saveChanges();
    void resetChanges();
    void setFavoriteLevel(int level);
    void addTag();
    void removeTag(qint64 tagId);
    void revealInFolder();
    bool isDirty() const;

    Database *m_database = nullptr;
    qint64 m_bookId = 0;
    std::optional<Book> m_book;
    QList<BookFile> m_files;
    QList<Tag> m_tags;
    int m_hoverStar = 0;   // 0 = 没有悬停，1~5 = 预览到第几颗星

    // 顶部封面 / 标题区
    CoverPlaceholder *m_cover = nullptr;
    QLabel *m_typeBadge = nullptr;
    QLabel *m_kindBadge = nullptr;
    QLabel *m_sourceBadge = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_metaLineLabel = nullptr;
    QLabel *m_favoriteState = nullptr;
    QList<QToolButton *> m_starButtons;
    QPushButton *m_readBtn = nullptr;
    QPushButton *m_revealBtn = nullptr;

    // 左侧“基本信息”编辑区
    QLineEdit *m_titleEdit = nullptr;
    QLineEdit *m_authorEdit = nullptr;
    QPlainTextEdit *m_descEdit = nullptr;
    QLabel *m_dirtyLabel = nullptr;
    QPushButton *m_resetBtn = nullptr;
    QPushButton *m_saveBtn = nullptr;

    // 右侧“文件信息”区
    QLabel *m_infoType = nullptr;
    QLabel *m_infoFormat = nullptr;
    QLabel *m_infoCount = nullptr;
    QLabel *m_infoSize = nullptr;
    QLabel *m_infoAdded = nullptr;
    QLabel *m_infoPath = nullptr;

    // 右侧“标签”区
    QWidget *m_tagsHost = nullptr;
    QLayout *m_tagsLayout = nullptr;
    QLineEdit *m_tagEdit = nullptr;
    QPushButton *m_addTagBtn = nullptr;
    QLabel *m_tagsEmptyLabel = nullptr;
};
