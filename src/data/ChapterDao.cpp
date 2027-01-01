#include "ChapterDao.h"

#include "DaoUtil.h"
#include "Database.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>

namespace {

Chapter readChapter(const QSqlRecord &rec)
{
    Chapter c;
    c.id = rec.value(QStringLiteral("id")).toLongLong();
    c.bookId = rec.value(QStringLiteral("book_id")).toLongLong();
    c.fileId = rec.value(QStringLiteral("file_id")).toLongLong();
    c.indexNo = rec.value(QStringLiteral("index_no")).toInt();
    c.title = rec.value(QStringLiteral("title")).toString();
    c.wordCount = rec.value(QStringLiteral("word_count")).toInt();
    c.description = rec.value(QStringLiteral("description")).toString();
    c.author = rec.value(QStringLiteral("author")).toString();
    c.originalTitle = rec.value(QStringLiteral("original_title")).toString();
    c.publishedOn = rec.value(QStringLiteral("published_on")).toString();
    return c;
}

} // namespace

ChapterDao::ChapterDao(Database &database)
    : m_db(database)
{
}

qint64 ChapterDao::add(const Chapter &chapter, QString *error)
{
    if (chapter.bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return -1;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO chapters (book_id, file_id, index_no, title, word_count, description, author, original_title, published_on) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(chapter.bookId);
    q.addBindValue(DaoUtil::nullableId(chapter.fileId));
    q.addBindValue(chapter.indexNo);
    q.addBindValue(DaoUtil::text(chapter.title));
    q.addBindValue(chapter.wordCount);
    q.addBindValue(DaoUtil::text(chapter.description));
    q.addBindValue(DaoUtil::text(chapter.author));
    q.addBindValue(DaoUtil::text(chapter.originalTitle));
    q.addBindValue(DaoUtil::text(chapter.publishedOn));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

bool ChapterDao::replaceForBook(qint64 bookId, const QList<Chapter> &chapters, QString *error)
{
    if (bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return false;
    }
    QSqlDatabase d = m_db.db();
    if (!d.transaction()) {
        DaoUtil::setError(error, QStringLiteral("开启事务失败: %1").arg(d.lastError().text()));
        return false;
    }

    QSqlQuery del(d);
    del.prepare(QStringLiteral("DELETE FROM chapters WHERE book_id = ?"));
    del.addBindValue(bookId);
    if (!del.exec()) {
        DaoUtil::setError(error, del);
        d.rollback();
        return false;
    }

    QSqlQuery ins(d);
    if (!ins.prepare(QStringLiteral(
            "INSERT INTO chapters (book_id, file_id, index_no, title, word_count, description, author, original_title, published_on) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"))) {
        DaoUtil::setError(error, ins);
        d.rollback();
        return false;
    }
    for (const Chapter &c : chapters) {
        ins.bindValue(0, bookId);
        ins.bindValue(1, DaoUtil::nullableId(c.fileId));
        ins.bindValue(2, c.indexNo);
        ins.bindValue(3, DaoUtil::text(c.title));
        ins.bindValue(4, c.wordCount);
        ins.bindValue(5, DaoUtil::text(c.description));
        ins.bindValue(6, DaoUtil::text(c.author));
        ins.bindValue(7, DaoUtil::text(c.originalTitle));
        ins.bindValue(8, DaoUtil::text(c.publishedOn));
        if (!ins.exec()) {
            DaoUtil::setError(error, ins);
            d.rollback();
            return false;
        }
    }

    if (!d.commit()) {
        DaoUtil::setError(error, QStringLiteral("提交事务失败: %1").arg(d.lastError().text()));
        d.rollback();
        return false;
    }
    return true;
}

QList<Chapter> ChapterDao::listByBook(qint64 bookId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM chapters WHERE book_id = ? ORDER BY index_no ASC, id ASC"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<Chapter> result;
    while (q.next())
        result.append(readChapter(q.record()));
    return result;
}

int ChapterDao::countByBook(qint64 bookId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM chapters WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec() || !q.next()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.value(0).toInt();
}
