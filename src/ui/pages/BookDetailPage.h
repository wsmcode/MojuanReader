#pragma once

#include "data/Models.h"

#include <QList>
#include <QScrollArea>
#include <QString>

#include <optional>

class CoverPlaceholder;
class Database;
class QLabel;
class QLayout;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QVBoxLayout;
class QWidget;

/**
 * “简介”页面（第 9 步，当前页模式）：
 *  - 默认是干净只读视图：封面 + 标题 / 作者 / 出版信息 + 星级 + 简介正文 + 文件信息 + 标签
 *  - 标题 / 作者 / 简介只有点击「编辑」后才出现输入框；「取消」放弃修改，「保存修改」写回书库并回到只读视图
 *  - 收藏与评分：1~5 颗星写回 books.favorite_level（0 表示未收藏），再次点击同一颗可清除
 *  - 标签：已选标签可点 × 移除；下方是现成的漫画 / 小说标签池（TagCatalog），点击即可添加或移除；
 *          也支持在「自定义」输入框里回车添加自己的标签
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
    void refreshHeader();
    void refreshReadView();
    void refreshTags();
    void rebuildTagPool();
    void refreshStars();
    void refreshFileInfo();
    void enterEditMode();
    void leaveEditMode();
    void saveChanges();
    void setFavoriteLevel(int level);
    void togglePoolTag(const QString &name);
    bool addTagByName(const QString &name, const QString &kind);
    void addCustomTag();
    void removeTag(qint64 tagId);
    void revealInFolder();
    bool isTagAttached(const QString &name) const;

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

    // 简介卡片：只读视图 / 编辑视图
    QPushButton *m_editBtn = nullptr;
    QWidget *m_readView = nullptr;
    QLabel *m_descDisplay = nullptr;
    QWidget *m_editView = nullptr;
    QLineEdit *m_titleEdit = nullptr;
    QLineEdit *m_authorEdit = nullptr;
    QPlainTextEdit *m_descEdit = nullptr;
    QPushButton *m_cancelEditBtn = nullptr;
    QPushButton *m_saveBtn = nullptr;

    // 文件信息区
    QLabel *m_infoType = nullptr;
    QLabel *m_infoFormat = nullptr;
    QLabel *m_infoCount = nullptr;
    QLabel *m_infoSize = nullptr;
    QLabel *m_infoAdded = nullptr;
    QLabel *m_infoPath = nullptr;

    // 标签区：已选标签 + 现成标签池 + 自定义输入
    QLabel *m_tagCountLabel = nullptr;
    QWidget *m_tagsHost = nullptr;
    QLayout *m_tagsLayout = nullptr;
    QLabel *m_poolTitleLabel = nullptr;
    QWidget *m_poolHost = nullptr;
    QVBoxLayout *m_poolLayout = nullptr;
    QLineEdit *m_tagEdit = nullptr;
    QPushButton *m_addTagBtn = nullptr;
};
