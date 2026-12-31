#include "BookDao.h"

#include "DaoUtil.h"
#include "Database.h"

#include <QSqlError>
#include <QSqlRecord>
#include <QSqlQuery>
#include <QStringList>
#include <QVariant>

namespace {

Book readBook(const QSqlRecord &rec)
{
    Book b;
    b.id = rec.value(QStringLiteral("id")).toLongLong();
    b.type = bookTypeFromString(rec.value(QStringLiteral("type")).toString());
    b.title = rec.value(QStringLiteral("title")).toString();
    b.originalTitle = rec.value(QStringLiteral("original_title")).toString();
    b.author = rec.value(QStringLiteral("author")).toString();
    b.description = rec.value(QStringLiteral("description")).toString();
    b.coverPath = rec.value(QStringLiteral("cover_path")).toString();
    b.publishedOn = rec.value(QStringLiteral("published_on")).toString();
    b.sourceKey = rec.value(QStringLiteral("source_key")).toString();
    b.favoriteLevel = rec.value(QStringLiteral("favorite_level")).toInt();
    b.createdAt = rec.value(QStringLiteral("created_at")).toLongLong();
    b.updatedAt = rec.value(QStringLiteral("updated_at")).toLongLong();
    return b;
}

/** 把 ShelfQuery 里的筛选条件拼成 WHERE 子句 + 绑定值（list 和 count 共用） */
void buildWhere(const ShelfQuery &query, QStringList &where, QVariantList &binds)
{
    if (query.type.has_value()) {
        where << QStringLiteral("b.type = ?");
        binds << toDbString(*query.type);
    }
    if (!query.search.trimmed().isEmpty()) {
        // 全维度检索：书名 / 原名 / 作者 / 简介全文 / 出版时间（年份）/ 标签名
        where << QStringLiteral(
            "(b.title LIKE ? ESCAPE '\\' OR b.original_title LIKE ? ESCAPE '\\' "
            "OR b.author LIKE ? ESCAPE '\\' OR b.description LIKE ? ESCAPE '\\' "
            "OR b.published_on LIKE ? ESCAPE '\\' "
            "OR EXISTS (SELECT 1 FROM book_tags sbt JOIN tags st ON st.id = sbt.tag_id "
            "           WHERE sbt.book_id = b.id AND st.name LIKE ? ESCAPE '\\'))");
        const QString kw = QStringLiteral("%%1%").arg(DaoUtil::escapeLike(query.search.trimmed()));
        binds << kw << kw << kw << kw << kw << kw;
    }
    if (query.tagId > 0) {
        where << QStringLiteral("EXISTS (SELECT 1 FROM book_tags bt WHERE bt.book_id = b.id AND bt.tag_id = ?)");
        binds << query.tagId;
    }
    if (!query.tagIds.isEmpty()) {
        QStringList parts;
        for (qint64 tid : query.tagIds) {
            if (tid <= 0)
                continue;
            parts << QStringLiteral("EXISTS (SELECT 1 FROM book_tags bt WHERE bt.book_id = b.id AND bt.tag_id = ?)");
            binds << tid;
        }
        if (!parts.isEmpty()) {
            // AND：每个标签一个 EXISTS，用 AND 连起来；OR：同样的子句用 OR 包在一对括号里
            where << (query.tagMatchAll ? parts.join(QStringLiteral(" AND "))
                                        : QStringLiteral("(%1)").arg(parts.join(QStringLiteral(" OR "))));
        }
    }
    switch (query.readState) {
    case ShelfQuery::ReadState::Unread:
        where << QStringLiteral("(rp.book_id IS NULL OR COALESCE(rp.percent, 0.0) <= 0.0)");
        break;
    case ShelfQuery::ReadState::Reading:
        where << QStringLiteral("(rp.book_id IS NOT NULL AND COALESCE(rp.percent, 0.0) > 0.0 AND COALESCE(rp.finished, 0) = 0)");
        break;
    case ShelfQuery::ReadState::Finished:
        where << QStringLiteral("COALESCE(rp.finished, 0) != 0");
        break;
    case ShelfQuery::ReadState::Any:
    default:
        break;
    }
    if (query.collectionId > 0) {
        where << QStringLiteral("EXISTS (SELECT 1 FROM collection_books cb WHERE cb.book_id = b.id AND cb.collection_id = ?)");
        binds << query.collectionId;
    }
    if (query.categoryId > 0) {
        where << QStringLiteral("EXISTS (SELECT 1 FROM book_categories bc WHERE bc.book_id = b.id AND bc.category_id = ?)");
        binds << query.categoryId;
    }
    if (query.favoriteFolderId > 0) {
        where << QStringLiteral("EXISTS (SELECT 1 FROM favorite_books fb WHERE fb.book_id = b.id AND fb.folder_id = ?)");
        binds << query.favoriteFolderId;
    }
    if (query.favoriteOnly) {
        where << QStringLiteral("(b.favorite_level > 0 OR EXISTS (SELECT 1 FROM favorite_books fb WHERE fb.book_id = b.id))");
    }
    if (query.minFavoriteLevel > 0) {
        where << QStringLiteral("b.favorite_level >= ?");
        binds << qBound(1, query.minFavoriteLevel, 5);
    }
}

const char *orderByFor(ShelfQuery::Sort sort)
{
    switch (sort) {
    case ShelfQuery::Sort::CreatedDesc:  return "b.created_at DESC, b.id DESC";
    case ShelfQuery::Sort::TitleAsc:     return "b.title COLLATE NOCASE ASC, b.id ASC";
    case ShelfQuery::Sort::PublishedDesc:
        return "CASE WHEN b.published_on = '' THEN 1 ELSE 0 END, b.published_on DESC, b.id DESC";
    case ShelfQuery::Sort::FavoriteDesc: return "b.favorite_level DESC, b.updated_at DESC, b.id DESC";
    case ShelfQuery::Sort::LastReadDesc: return "COALESCE(rp.updated_at, 0) DESC, b.id DESC";
    case ShelfQuery::Sort::ReadCountDesc:
        return "(SELECT COUNT(*) FROM reading_history h WHERE h.book_id = b.id) DESC, b.id DESC";
    case ShelfQuery::Sort::FileSizeDesc:
        return "(SELECT COALESCE(SUM(f.file_size), 0) FROM book_files f WHERE f.book_id = b.id) DESC, b.id DESC";
    case ShelfQuery::Sort::UpdatedDesc:
    default:                             return "b.updated_at DESC, b.id DESC";
    }
}

} // namespace

BookDao::BookDao(Database &database)
    : m_db(database)
{
}

qint64 BookDao::insert(const Book &book, QString *error)
{
    if (book.title.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("标题不能为空"));
        return -1;
    }
    const qint64 now = DaoUtil::now();
    const qint64 created = book.createdAt > 0 ? book.createdAt : now;
    const qint64 updated = book.updatedAt > 0 ? book.updatedAt : created;

    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO books (type, title, original_title, author, description, cover_path, "
        "                   published_on, source_key, favorite_level, created_at, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(toDbString(book.type));
    q.addBindValue(DaoUtil::text(book.title.trimmed()));
    q.addBindValue(DaoUtil::text(book.originalTitle));
    q.addBindValue(DaoUtil::text(book.author));
    q.addBindValue(DaoUtil::text(book.description));
    q.addBindValue(DaoUtil::text(book.coverPath));
    q.addBindValue(DaoUtil::text(book.publishedOn));
    q.addBindValue(book.sourceKey.isEmpty() ? QStringLiteral("local") : DaoUtil::text(book.sourceKey));
    q.addBindValue(book.favoriteLevel);
    q.addBindValue(created);
    q.addBindValue(updated);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

bool BookDao::update(const Book &book, QString *error)
{
    if (book.id <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的条目 id"));
        return false;
    }
    if (book.title.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("标题不能为空"));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "UPDATE books SET type = ?, title = ?, original_title = ?, author = ?, description = ?, "
        "                 cover_path = ?, published_on = ?, source_key = ?, favorite_level = ?, "
        "                 updated_at = ? "
        "WHERE id = ?"));
    q.addBindValue(toDbString(book.type));
    q.addBindValue(DaoUtil::text(book.title.trimmed()));
    q.addBindValue(DaoUtil::text(book.originalTitle));
    q.addBindValue(DaoUtil::text(book.author));
    q.addBindValue(DaoUtil::text(book.description));
    q.addBindValue(DaoUtil::text(book.coverPath));
    q.addBindValue(DaoUtil::text(book.publishedOn));
    q.addBindValue(book.sourceKey.isEmpty() ? QStringLiteral("local") : DaoUtil::text(book.sourceKey));
    q.addBindValue(book.favoriteLevel);
    q.addBindValue(DaoUtil::now());
    q.addBindValue(book.id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    // 即使字段内容完全没变，SQLite 也会报告 1 行受影响；能执行到这里就说明条目存在
    return q.numRowsAffected() > 0;
}

bool BookDao::remove(qint64 id, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM books WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

std::optional<Book> BookDao::findById(qint64 id, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM books WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    return readBook(q.record());
}

QList<BookSummary> BookDao::list(const ShelfQuery &query, QString *error) const
{
    QStringList where;
    QVariantList binds;
    buildWhere(query, where, binds);

    QString sql = QStringLiteral(
        "SELECT b.*, "
        "       COALESCE(rp.percent, 0.0) AS rp_percent, "
        "       COALESCE(rp.finished, 0)  AS rp_finished, "
        "       COALESCE(rp.updated_at, 0) AS rp_updated_at, "
        "       (SELECT COUNT(*) FROM book_files f WHERE f.book_id = b.id) AS file_count, "
        "       (SELECT COUNT(*) FROM reading_history h WHERE h.book_id = b.id) AS read_count, "
        "       (SELECT COALESCE(SUM(f.file_size), 0) FROM book_files f WHERE f.book_id = b.id) AS total_size "
        "FROM books b "
        "LEFT JOIN reading_progress rp ON rp.book_id = b.id ");
    if (!where.isEmpty())
        sql += QStringLiteral("WHERE ") + where.join(QStringLiteral(" AND ")) + QStringLiteral(" ");
    sql += QStringLiteral("ORDER BY ") + QString::fromLatin1(orderByFor(query.sort));
    if (query.limit >= 0)
        sql += QStringLiteral(" LIMIT %1 OFFSET %2").arg(query.limit).arg(qMax(0, query.offset));

    QSqlQuery q(m_db.db());
    if (!q.prepare(sql)) {
        DaoUtil::setError(error, q);
        return {};
    }
    for (const QVariant &v : binds)
        q.addBindValue(v);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }

    QList<BookSummary> result;
    while (q.next()) {
        const QSqlRecord rec = q.record();
        BookSummary s;
        s.book = readBook(rec);
        s.percent = rec.value(QStringLiteral("rp_percent")).toDouble();
        s.finished = rec.value(QStringLiteral("rp_finished")).toInt() != 0;
        s.lastReadAt = rec.value(QStringLiteral("rp_updated_at")).toLongLong();
        s.fileCount = rec.value(QStringLiteral("file_count")).toInt();
        s.readCount = rec.value(QStringLiteral("read_count")).toInt();
        s.totalSize = rec.value(QStringLiteral("total_size")).toLongLong();
        result.append(s);
    }
    return result;
}

int BookDao::count(const ShelfQuery &query, QString *error) const
{
    QStringList where;
    QVariantList binds;
    buildWhere(query, where, binds);

    QString sql = QStringLiteral("SELECT COUNT(*) FROM books b "
                                 "LEFT JOIN reading_progress rp ON rp.book_id = b.id ");
    if (!where.isEmpty())
        sql += QStringLiteral("WHERE ") + where.join(QStringLiteral(" AND "));

    QSqlQuery q(m_db.db());
    if (!q.prepare(sql)) {
        DaoUtil::setError(error, q);
        return -1;
    }
    for (const QVariant &v : binds)
        q.addBindValue(v);
    if (!q.exec() || !q.next()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.value(0).toInt();
}
