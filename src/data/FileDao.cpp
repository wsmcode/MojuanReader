#include "FileDao.h"

#include "DaoUtil.h"
#include "Database.h"

#include <QSqlQuery>
#include <QSqlRecord>

namespace {

BookFile readFile(const QSqlRecord &rec)
{
    BookFile f;
    f.id = rec.value(QStringLiteral("id")).toLongLong();
    f.bookId = rec.value(QStringLiteral("book_id")).toLongLong();
    f.path = rec.value(QStringLiteral("path")).toString();
    f.kind = fileKindFromString(rec.value(QStringLiteral("kind")).toString());
    f.fileSize = rec.value(QStringLiteral("file_size")).toLongLong();
    f.modifiedAt = rec.value(QStringLiteral("modified_at")).toLongLong();
    f.md5 = rec.value(QStringLiteral("md5")).toString();
    f.sortOrder = rec.value(QStringLiteral("sort_order")).toInt();
    f.status = fileStatusFromString(rec.value(QStringLiteral("status")).toString());
    f.addedAt = rec.value(QStringLiteral("added_at")).toLongLong();
    return f;
}

} // namespace

FileDao::FileDao(Database &database)
    : m_db(database)
{
}

qint64 FileDao::add(const BookFile &file, QString *error)
{
    if (file.bookId <= 0 || file.path.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("book_id 或 path 无效"));
        return -1;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO book_files (book_id, path, kind, file_size, modified_at, md5, sort_order, status, added_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(file.bookId);
    q.addBindValue(DaoUtil::text(file.path));
    q.addBindValue(toDbString(file.kind));
    q.addBindValue(file.fileSize);
    q.addBindValue(file.modifiedAt);
    q.addBindValue(DaoUtil::text(file.md5));
    q.addBindValue(file.sortOrder);
    q.addBindValue(toDbString(file.status));
    q.addBindValue(file.addedAt > 0 ? file.addedAt : DaoUtil::now());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

bool FileDao::update(const BookFile &file, QString *error)
{
    if (file.id <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的文件 id"));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "UPDATE book_files SET book_id = ?, path = ?, kind = ?, file_size = ?, modified_at = ?, "
        "                     md5 = ?, sort_order = ?, status = ? "
        "WHERE id = ?"));
    q.addBindValue(file.bookId);
    q.addBindValue(DaoUtil::text(file.path));
    q.addBindValue(toDbString(file.kind));
    q.addBindValue(file.fileSize);
    q.addBindValue(file.modifiedAt);
    q.addBindValue(DaoUtil::text(file.md5));
    q.addBindValue(file.sortOrder);
    q.addBindValue(toDbString(file.status));
    q.addBindValue(file.id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool FileDao::remove(qint64 id, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM book_files WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool FileDao::setStatus(qint64 id, FileStatus status, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE book_files SET status = ? WHERE id = ?"));
    q.addBindValue(toDbString(status));
    q.addBindValue(id);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QList<BookFile> FileDao::listByBook(qint64 bookId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM book_files WHERE book_id = ? ORDER BY sort_order ASC, id ASC"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<BookFile> result;
    while (q.next())
        result.append(readFile(q.record()));
    return result;
}

QList<BookFile> FileDao::findByMd5(const QString &md5, QString *error) const
{
    QList<BookFile> result;
    if (md5.trimmed().isEmpty())
        return result;   // 空 MD5 不参与去重

    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM book_files WHERE md5 = ? ORDER BY id ASC"));
    q.addBindValue(md5);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return result;
    }
    while (q.next())
        result.append(readFile(q.record()));
    return result;
}

std::optional<BookFile> FileDao::findByPath(const QString &path, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM book_files WHERE path = ? ORDER BY id ASC LIMIT 1"));
    q.addBindValue(path);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    return readFile(q.record());
}
