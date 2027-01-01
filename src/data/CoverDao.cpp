#include "CoverDao.h"

#include "DaoUtil.h"
#include "Database.h"

#include <QFileInfo>
#include <QSqlQuery>
#include <QSqlRecord>

namespace {

BookCover readCover(const QSqlRecord &rec)
{
    BookCover c;
    c.id = rec.value(QStringLiteral("id")).toLongLong();
    c.bookId = rec.value(QStringLiteral("book_id")).toLongLong();
    c.path = rec.value(QStringLiteral("path")).toString();
    c.source = rec.value(QStringLiteral("source")).toString();
    c.pageIndex = rec.value(QStringLiteral("page_index")).toInt();
    c.createdAt = rec.value(QStringLiteral("created_at")).toLongLong();
    c.sortOrder = rec.value(QStringLiteral("sort_order")).toInt();
    return c;
}

} // namespace

CoverDao::CoverDao(Database &database)
    : m_db(database)
{
}

QList<BookCover> CoverDao::listByBook(qint64 bookId, QString *error) const
{
    QList<BookCover> out;
    if (bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的条目 id"));
        return out;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT id, book_id, path, source, page_index, created_at, sort_order "
        "FROM book_covers WHERE book_id = ? ORDER BY sort_order, id"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return out;
    }
    while (q.next())
        out.append(readCover(q.record()));
    return out;
}

qint64 CoverDao::add(qint64 bookId, const QString &path, const QString &source,
                     int pageIndex, QString *error)
{
    if (bookId <= 0 || path.trimmed().isEmpty()) {
        DaoUtil::setError(error, QStringLiteral("封面所属条目或封面路径无效"));
        return -1;
    }
    int nextOrder = 0;
    {
        QSqlQuery q(m_db.db());
        q.prepare(QStringLiteral("SELECT COALESCE(MAX(sort_order), -1) + 1 FROM book_covers WHERE book_id = ?"));
        q.addBindValue(bookId);
        if (q.exec() && q.next())
            nextOrder = q.value(0).toInt();
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO book_covers (book_id, path, source, page_index, created_at, sort_order) "
        "VALUES (?, ?, ?, ?, ?, ?)"));
    q.addBindValue(bookId);
    q.addBindValue(DaoUtil::text(path));
    q.addBindValue(DaoUtil::text(source.trimmed().isEmpty() ? QStringLiteral("manual") : source.trimmed()));
    q.addBindValue(qMax(0, pageIndex));
    q.addBindValue(DaoUtil::now());
    q.addBindValue(nextOrder);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

bool CoverDao::remove(qint64 coverId, QString *error)
{
    if (coverId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的封面 id"));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM book_covers WHERE id = ?"));
    q.addBindValue(coverId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool CoverDao::setActive(qint64 bookId, qint64 coverId, QString *error)
{
    if (bookId <= 0 || coverId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的条目或封面 id"));
        return false;
    }
    QString path;
    {
        QSqlQuery q(m_db.db());
        q.prepare(QStringLiteral("SELECT path FROM book_covers WHERE id = ? AND book_id = ?"));
        q.addBindValue(coverId);
        q.addBindValue(bookId);
        if (!q.exec()) {
            DaoUtil::setError(error, q);
            return false;
        }
        if (!q.next()) {
            DaoUtil::setError(error, QStringLiteral("这个封面不属于当前书籍，可能已被删除"));
            return false;
        }
        path = q.value(0).toString();
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE books SET cover_path = ?, updated_at = ? WHERE id = ?"));
    q.addBindValue(DaoUtil::text(path));
    q.addBindValue(DaoUtil::now());
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool CoverDao::seedAutoIfEmpty(qint64 bookId, const QString &currentCoverPath, QString *error)
{
    if (bookId <= 0)
        return false;
    {
        QSqlQuery q(m_db.db());
        q.prepare(QStringLiteral("SELECT COUNT(*) FROM book_covers WHERE book_id = ?"));
        q.addBindValue(bookId);
        if (!q.exec()) {
            DaoUtil::setError(error, q);
            return false;
        }
        if (q.next() && q.value(0).toInt() > 0)
            return true;
    }
    if (currentCoverPath.trimmed().isEmpty() || !QFileInfo::exists(currentCoverPath))
        return true;   // 没封面可补，不算失败
    const QString fileName = QFileInfo(currentCoverPath).fileName();
    const bool manual = fileName.startsWith(QStringLiteral("custom_"));
    return add(bookId, currentCoverPath, manual ? QStringLiteral("manual") : QStringLiteral("auto"),
               manual ? 0 : 1, error) > 0;
}
