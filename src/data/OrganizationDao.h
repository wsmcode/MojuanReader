#pragma once

#include "Models.h"

#include <QList>
#include <QString>

#include <optional>

class Database;

/**
 * 组织类 DAO：标签、合集、收藏夹（树）、手动分类（树）。
 * 这些都是“多对多 / 树形”关系，全靠外键 + 事务 + 唯一索引保证一致。
 */
class OrganizationDao
{
public:
    explicit OrganizationDao(Database &database);

    // ---- 标签 ----
    qint64 ensureTag(const QString &name, const QString &kind = QStringLiteral("custom"),
                     QString *error = nullptr);
    std::optional<Tag> findTagByName(const QString &name,
                                     const QString &kind = QStringLiteral("custom"),
                                     QString *error = nullptr) const;
    QList<Tag> listTags(const QString &kind = QString(), QString *error = nullptr) const;
    bool deleteTag(qint64 tagId, QString *error = nullptr);
    bool addTagToBook(qint64 bookId, qint64 tagId, QString *error = nullptr);
    bool removeTagFromBook(qint64 bookId, qint64 tagId, QString *error = nullptr);
    QList<Tag> tagsForBook(qint64 bookId, QString *error = nullptr) const;

    // ---- 合集 ----
    qint64 createCollection(const Collection &collection, QString *error = nullptr);
    bool updateCollection(const Collection &collection, QString *error = nullptr);
    std::optional<Collection> findCollection(qint64 id, QString *error = nullptr) const;
    QList<Collection> listCollections(QString *error = nullptr) const;
    bool deleteCollection(qint64 id, QString *error = nullptr);
    bool addBookToCollection(qint64 collectionId, qint64 bookId, int sortOrder = 0,
                             const QString &label = QString(), QString *error = nullptr);
    bool removeBookFromCollection(qint64 collectionId, qint64 bookId, QString *error = nullptr);
    QList<qint64> booksInCollection(qint64 collectionId, QString *error = nullptr) const;
    QList<CollectionEntry> collectionEntries(qint64 collectionId, QString *error = nullptr) const;
    bool moveBookBetweenCollections(qint64 fromCollectionId, qint64 toCollectionId, qint64 bookId,
                                    QString *error = nullptr);
    /** 书架分组语义：一本书只属于一个分组。collectionId <= 0 表示移出所有分组；否则先移出原分组再加入目标分组并追加到末尾 */
    bool setBookCollection(qint64 bookId, qint64 collectionId, QString *error = nullptr);
    bool reorderCollectionBooks(qint64 collectionId, const QList<qint64> &bookIds,
                                QString *error = nullptr);
    bool setCollectionBookLabel(qint64 collectionId, qint64 bookId, const QString &label,
                                QString *error = nullptr);
    bool isDescendantCollection(qint64 collectionId, qint64 possibleDescendant,
                                QString *error = nullptr) const;

    // ---- 收藏夹（树） ----
    qint64 createFavoriteFolder(const QString &name, qint64 parentId = 0, int sortOrder = 0,
                                QString *error = nullptr);
    QList<FavoriteFolder> listFavoriteFolders(QString *error = nullptr) const;
    bool deleteFavoriteFolder(qint64 id, QString *error = nullptr);
    bool addBookToFavoriteFolder(qint64 folderId, qint64 bookId, QString *error = nullptr);
    bool removeBookFromFavoriteFolder(qint64 folderId, qint64 bookId, QString *error = nullptr);
    QList<qint64> booksInFavoriteFolder(qint64 folderId, QString *error = nullptr) const;

    // ---- 手动分类（树） ----
    qint64 createCategory(const QString &name, qint64 parentId = 0, int sortOrder = 0,
                          QString *error = nullptr);
    QList<Category> listCategories(QString *error = nullptr) const;
    bool deleteCategory(qint64 id, QString *error = nullptr);
    bool addBookToCategory(qint64 categoryId, qint64 bookId, QString *error = nullptr);
    bool removeBookFromCategory(qint64 categoryId, qint64 bookId, QString *error = nullptr);
    QList<qint64> booksInCategory(qint64 categoryId, QString *error = nullptr) const;

private:
    Database &m_db;
};
