#include "OrganizationDao.h"

#include "DaoUtil.h"
#include "Database.h"

#include <QSqlQuery>
#include <QSqlRecord>

OrganizationDao::OrganizationDao(Database &database)
    : m_db(database)
{
}

// ======================= 标签 =======================

qint64 OrganizationDao::ensureTag(const QString &name, const QString &kind, QString *error)
{
    const QString cleanName = name.trimmed();
    const QString cleanKind = kind.trimmed().isEmpty() ? QStringLiteral("custom") : kind.trimmed();
    if (cleanName.isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("标签名不能为空"));
        return -1;
    }
    if (auto existing = findTagByName(cleanName, cleanKind, error))
        return existing->id;

    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT INTO tags (name, kind, created_at) VALUES (?, ?, ?)"));
    q.addBindValue(DaoUtil::text(cleanName));
    q.addBindValue(DaoUtil::text(cleanKind));
    q.addBindValue(DaoUtil::now());
    if (!q.exec()) {
        // 如果恰好被其他连接插入了同名标签，唯一约束会报错，这里再查一次兜底
        if (auto again = findTagByName(cleanName, cleanKind, nullptr))
            return again->id;
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

std::optional<Tag> OrganizationDao::findTagByName(const QString &name, const QString &kind,
                                                  QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM tags WHERE name = ? AND kind = ?"));
    q.addBindValue(name.trimmed());
    q.addBindValue(kind.trimmed().isEmpty() ? QStringLiteral("custom") : kind.trimmed());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    Tag t;
    t.id = q.value(0).toLongLong();
    t.name = q.value(1).toString();
    t.kind = q.value(2).toString();
    t.createdAt = q.value(3).toLongLong();
    return t;
}

QList<Tag> OrganizationDao::listTags(const QString &kind, QString *error) const
{
    QSqlQuery q(m_db.db());
    if (kind.trimmed().isEmpty()) {
        q.prepare(QStringLiteral("SELECT * FROM tags ORDER BY kind ASC, name COLLATE NOCASE ASC, id ASC"));
    } else {
        q.prepare(QStringLiteral("SELECT * FROM tags WHERE kind = ? ORDER BY name COLLATE NOCASE ASC, id ASC"));
        q.addBindValue(kind.trimmed());
    }
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<Tag> result;
    while (q.next()) {
        Tag t;
        t.id = q.value(0).toLongLong();
        t.name = q.value(1).toString();
        t.kind = q.value(2).toString();
        t.createdAt = q.value(3).toLongLong();
        result.append(t);
    }
    return result;
}

bool OrganizationDao::deleteTag(qint64 tagId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM tags WHERE id = ?"));
    q.addBindValue(tagId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool OrganizationDao::addTagToBook(qint64 bookId, qint64 tagId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO book_tags (book_id, tag_id) VALUES (?, ?)"));
    q.addBindValue(bookId);
    q.addBindValue(tagId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

bool OrganizationDao::removeTagFromBook(qint64 bookId, qint64 tagId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM book_tags WHERE book_id = ? AND tag_id = ?"));
    q.addBindValue(bookId);
    q.addBindValue(tagId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QList<Tag> OrganizationDao::tagsForBook(qint64 bookId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT t.* FROM tags t JOIN book_tags bt ON bt.tag_id = t.id "
        "WHERE bt.book_id = ? ORDER BY t.kind ASC, t.name COLLATE NOCASE ASC"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<Tag> result;
    while (q.next()) {
        Tag t;
        t.id = q.value(0).toLongLong();
        t.name = q.value(1).toString();
        t.kind = q.value(2).toString();
        t.createdAt = q.value(3).toLongLong();
        result.append(t);
    }
    return result;
}

// ======================= 合集 =======================

qint64 OrganizationDao::createCollection(const Collection &collection, QString *error)
{
    if (collection.name.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("合集名不能为空"));
        return -1;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO collections (name, kind, parent_id, created_at) VALUES (?, ?, ?, ?)"));
    q.addBindValue(DaoUtil::text(collection.name.trimmed()));
    q.addBindValue(toDbString(collection.kind));
    q.addBindValue(DaoUtil::nullableId(collection.parentId));
    q.addBindValue(collection.createdAt > 0 ? collection.createdAt : DaoUtil::now());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

std::optional<Collection> OrganizationDao::findCollection(qint64 id, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM collections WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    Collection c;
    c.id = q.value(0).toLongLong();
    c.name = q.value(1).toString();
    c.kind = collectionKindFromString(q.value(2).toString());
    c.parentId = q.value(3).toLongLong();
    c.createdAt = q.value(4).toLongLong();
    return c;
}

bool OrganizationDao::isDescendantCollection(qint64 collectionId, qint64 possibleDescendant,
                                            QString *error) const
{
    if (collectionId <= 0 || possibleDescendant <= 0)
        return false;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "WITH RECURSIVE ancestors(id, parent_id) AS ("
        "  SELECT id, parent_id FROM collections WHERE id = ?"
        "  UNION ALL"
        "  SELECT c.id, c.parent_id FROM collections c JOIN ancestors a ON c.id = a.parent_id"
        "  WHERE a.parent_id IS NOT NULL"
        ") SELECT COUNT(*) FROM ancestors WHERE id = ?"));
    q.addBindValue(possibleDescendant);
    q.addBindValue(collectionId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.next() && q.value(0).toInt() > 0;
}

bool OrganizationDao::updateCollection(const Collection &collection, QString *error)
{
    if (collection.id <= 0 || collection.name.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("合集名不能为空"));
        return false;
    }
    if (collection.parentId == collection.id) {
        DaoUtil::setError(error, QStringLiteral("合集不能嵌套到自身下面"));
        return false;
    }
    if (collection.parentId > 0 && isDescendantCollection(collection.id, collection.parentId, error)) {
        DaoUtil::setError(error, QStringLiteral("合集不能移动到自己的子合集下面"));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "UPDATE collections SET name = ?, kind = ?, parent_id = ? WHERE id = ?"));
    q.addBindValue(DaoUtil::text(collection.name.trimmed()));
    q.addBindValue(toDbString(collection.kind));
    q.addBindValue(DaoUtil::nullableId(collection.parentId));
    q.addBindValue(collection.id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QList<Collection> OrganizationDao::listCollections(QString *error) const
{
    QSqlQuery q(m_db.db());
    if (!q.exec(QStringLiteral("SELECT * FROM collections ORDER BY COALESCE(parent_id, 0), name COLLATE NOCASE, id"))) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<Collection> result;
    while (q.next()) {
        Collection c;
        c.id = q.value(0).toLongLong();
        c.name = q.value(1).toString();
        c.kind = collectionKindFromString(q.value(2).toString());
        c.parentId = q.value(3).toLongLong();
        c.createdAt = q.value(4).toLongLong();
        result.append(c);
    }
    return result;
}

bool OrganizationDao::deleteCollection(qint64 id, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM collections WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool OrganizationDao::addBookToCollection(qint64 collectionId, qint64 bookId, int sortOrder,
                                          const QString &label, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO collection_books (collection_id, book_id, sort_order, label) VALUES (?, ?, ?, ?) "
        "ON CONFLICT(collection_id, book_id) DO UPDATE SET sort_order = excluded.sort_order, label = excluded.label"));
    q.addBindValue(collectionId);
    q.addBindValue(bookId);
    q.addBindValue(sortOrder);
    q.addBindValue(DaoUtil::text(label));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

bool OrganizationDao::removeBookFromCollection(qint64 collectionId, qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM collection_books WHERE collection_id = ? AND book_id = ?"));
    q.addBindValue(collectionId);
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QList<qint64> OrganizationDao::booksInCollection(qint64 collectionId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT book_id FROM collection_books WHERE collection_id = ? ORDER BY sort_order ASC, book_id ASC"));
    q.addBindValue(collectionId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<qint64> result;
    while (q.next())
        result.append(q.value(0).toLongLong());
    return result;
}

QList<CollectionEntry> OrganizationDao::collectionEntries(qint64 collectionId, QString *error) const
{
    QList<CollectionEntry> result;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT book_id, sort_order, label FROM collection_books "
        "WHERE collection_id = ? ORDER BY sort_order ASC, book_id ASC"));
    q.addBindValue(collectionId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return result;
    }
    while (q.next()) {
        CollectionEntry e;
        e.bookId = q.value(0).toLongLong();
        e.sortOrder = q.value(1).toInt();
        e.label = q.value(2).toString();
        result.append(e);
    }
    return result;
}

bool OrganizationDao::moveBookBetweenCollections(qint64 fromCollectionId, qint64 toCollectionId,
                                                 qint64 bookId, QString *error)
{
    if (fromCollectionId <= 0 || toCollectionId <= 0 || bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("合集条目无效"));
        return false;
    }
    if (fromCollectionId == toCollectionId)
        return true;
    QSqlDatabase d = m_db.db();
    if (!d.transaction()) {
        DaoUtil::setError(error, d.lastError().text());
        return false;
    }
    QSqlQuery maxQ(d);
    maxQ.prepare(QStringLiteral(
        "SELECT COALESCE(MAX(sort_order), -1) + 1 FROM collection_books WHERE collection_id = ?"));
    maxQ.addBindValue(toCollectionId);
    int nextOrder = 0;
    if (!maxQ.exec() || !maxQ.next()) {
        DaoUtil::setError(error, maxQ);
        d.rollback();
        return false;
    }
    nextOrder = maxQ.value(0).toInt();
    QSqlQuery del(d);
    del.prepare(QStringLiteral("DELETE FROM collection_books WHERE collection_id = ? AND book_id = ?"));
    del.addBindValue(fromCollectionId);
    del.addBindValue(bookId);
    if (!del.exec()) {
        DaoUtil::setError(error, del);
        d.rollback();
        return false;
    }
    QSqlQuery ins(d);
    ins.prepare(QStringLiteral(
        "INSERT INTO collection_books (collection_id, book_id, sort_order, label) VALUES (?, ?, ?, '') "
        "ON CONFLICT(collection_id, book_id) DO UPDATE SET sort_order = excluded.sort_order"));
    ins.addBindValue(toCollectionId);
    ins.addBindValue(bookId);
    ins.addBindValue(nextOrder);
    if (!ins.exec()) {
        DaoUtil::setError(error, ins);
        d.rollback();
        return false;
    }
    if (!d.commit()) {
        DaoUtil::setError(error, d.lastError().text());
        d.rollback();
        return false;
    }
    return true;
}

bool OrganizationDao::setBookCollection(qint64 bookId, qint64 collectionId, QString *error)
{
    if (bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("书籍条目无效"));
        return false;
    }
    QSqlDatabase d = m_db.db();
    if (!d.transaction()) {
        DaoUtil::setError(error, d.lastError().text());
        return false;
    }
    QSqlQuery del(d);
    del.prepare(QStringLiteral("DELETE FROM collection_books WHERE book_id = ?"));
    del.addBindValue(bookId);
    if (!del.exec()) {
        DaoUtil::setError(error, del);
        d.rollback();
        return false;
    }
    if (collectionId > 0) {
        QSqlQuery maxQ(d);
        maxQ.prepare(QStringLiteral(
            "SELECT COALESCE(MAX(sort_order), -1) + 1 FROM collection_books WHERE collection_id = ?"));
        maxQ.addBindValue(collectionId);
        int nextOrder = 0;
        if (!maxQ.exec() || !maxQ.next()) {
            DaoUtil::setError(error, maxQ);
            d.rollback();
            return false;
        }
        nextOrder = maxQ.value(0).toInt();
        QSqlQuery ins(d);
        ins.prepare(QStringLiteral(
            "INSERT INTO collection_books (collection_id, book_id, sort_order, label) VALUES (?, ?, ?, '')"));
        ins.addBindValue(collectionId);
        ins.addBindValue(bookId);
        ins.addBindValue(nextOrder);
        if (!ins.exec()) {
            DaoUtil::setError(error, ins);
            d.rollback();
            return false;
        }
    }
    if (!d.commit()) {
        DaoUtil::setError(error, d.lastError().text());
        d.rollback();
        return false;
    }
    return true;
}

bool OrganizationDao::reorderCollectionBooks(qint64 collectionId, const QList<qint64> &bookIds,
                                             QString *error)
{
    if (collectionId <= 0) {
        DaoUtil::setError(error, QStringLiteral("合集无效"));
        return false;
    }
    QSqlDatabase d = m_db.db();
    if (!d.transaction()) {
        DaoUtil::setError(error, d.lastError().text());
        return false;
    }
    QSqlQuery q(d);
    q.prepare(QStringLiteral(
        "UPDATE collection_books SET sort_order = ? WHERE collection_id = ? AND book_id = ?"));
    for (int i = 0; i < bookIds.size(); ++i) {
        q.bindValue(0, i);
        q.bindValue(1, collectionId);
        q.bindValue(2, bookIds.at(i));
        if (!q.exec()) {
            DaoUtil::setError(error, q);
            d.rollback();
            return false;
        }
    }
    if (!d.commit()) {
        DaoUtil::setError(error, d.lastError().text());
        d.rollback();
        return false;
    }
    return true;
}

bool OrganizationDao::setCollectionBookLabel(qint64 collectionId, qint64 bookId,
                                             const QString &label, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "UPDATE collection_books SET label = ? WHERE collection_id = ? AND book_id = ?"));
    q.addBindValue(DaoUtil::text(label.trimmed()));
    q.addBindValue(collectionId);
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

// ======================= 收藏夹（树） =======================

qint64 OrganizationDao::createFavoriteFolder(const QString &name, qint64 parentId, int sortOrder,
                                             QString *error)
{
    if (name.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("收藏夹名称不能为空"));
        return -1;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO favorite_folders (parent_id, name, sort_order) VALUES (?, ?, ?)"));
    q.addBindValue(DaoUtil::nullableId(parentId));
    q.addBindValue(DaoUtil::text(name.trimmed()));
    q.addBindValue(sortOrder);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

QList<FavoriteFolder> OrganizationDao::listFavoriteFolders(QString *error) const
{
    QSqlQuery q(m_db.db());
    if (!q.exec(QStringLiteral(
            "SELECT * FROM favorite_folders ORDER BY COALESCE(parent_id, 0), sort_order ASC, id ASC"))) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<FavoriteFolder> result;
    while (q.next()) {
        FavoriteFolder f;
        f.id = q.value(0).toLongLong();
        f.parentId = q.value(1).toLongLong();
        f.name = q.value(2).toString();
        f.sortOrder = q.value(3).toInt();
        result.append(f);
    }
    return result;
}

bool OrganizationDao::deleteFavoriteFolder(qint64 id, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM favorite_folders WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool OrganizationDao::addBookToFavoriteFolder(qint64 folderId, qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO favorite_books (folder_id, book_id, added_at) VALUES (?, ?, ?)"));
    q.addBindValue(folderId);
    q.addBindValue(bookId);
    q.addBindValue(DaoUtil::now());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

bool OrganizationDao::removeBookFromFavoriteFolder(qint64 folderId, qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM favorite_books WHERE folder_id = ? AND book_id = ?"));
    q.addBindValue(folderId);
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QList<qint64> OrganizationDao::booksInFavoriteFolder(qint64 folderId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT book_id FROM favorite_books WHERE folder_id = ? ORDER BY added_at ASC, book_id ASC"));
    q.addBindValue(folderId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<qint64> result;
    while (q.next())
        result.append(q.value(0).toLongLong());
    return result;
}

// ======================= 手动分类（树） =======================

qint64 OrganizationDao::createCategory(const QString &name, qint64 parentId, int sortOrder,
                                       QString *error)
{
    if (name.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("分类名不能为空"));
        return -1;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT INTO categories (parent_id, name, sort_order) VALUES (?, ?, ?)"));
    q.addBindValue(DaoUtil::nullableId(parentId));
    q.addBindValue(DaoUtil::text(name.trimmed()));
    q.addBindValue(sortOrder);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

QList<Category> OrganizationDao::listCategories(QString *error) const
{
    QSqlQuery q(m_db.db());
    if (!q.exec(QStringLiteral(
            "SELECT * FROM categories ORDER BY COALESCE(parent_id, 0), sort_order ASC, id ASC"))) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<Category> result;
    while (q.next()) {
        Category c;
        c.id = q.value(0).toLongLong();
        c.parentId = q.value(1).toLongLong();
        c.name = q.value(2).toString();
        c.sortOrder = q.value(3).toInt();
        result.append(c);
    }
    return result;
}

bool OrganizationDao::deleteCategory(qint64 id, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM categories WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool OrganizationDao::addBookToCategory(qint64 categoryId, qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO book_categories (category_id, book_id) VALUES (?, ?)"));
    q.addBindValue(categoryId);
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

bool OrganizationDao::removeBookFromCategory(qint64 categoryId, qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM book_categories WHERE category_id = ? AND book_id = ?"));
    q.addBindValue(categoryId);
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QList<qint64> OrganizationDao::booksInCategory(qint64 categoryId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT book_id FROM book_categories WHERE category_id = ? ORDER BY book_id ASC"));
    q.addBindValue(categoryId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<qint64> result;
    while (q.next())
        result.append(q.value(0).toLongLong());
    return result;
}
