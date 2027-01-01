#include "ReadingDao.h"

#include "DaoUtil.h"
#include "Database.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>

namespace {

ReadingProgress readProgress(const QSqlRecord &rec)
{
    ReadingProgress p;
    p.bookId = rec.value(QStringLiteral("book_id")).toLongLong();
    p.fileId = rec.value(QStringLiteral("file_id")).toLongLong();
    p.chapterId = rec.value(QStringLiteral("chapter_id")).toLongLong();
    p.pageIndex = rec.value(QStringLiteral("page_index")).toInt();
    p.pageCount = rec.value(QStringLiteral("page_count")).toInt();
    p.chapterIndex = rec.value(QStringLiteral("chapter_index")).toInt();
    p.position = rec.value(QStringLiteral("position")).toDouble();
    p.percent = rec.value(QStringLiteral("percent")).toDouble();
    p.finished = rec.value(QStringLiteral("finished")).toInt() != 0;
    p.updatedAt = rec.value(QStringLiteral("updated_at")).toLongLong();
    return p;
}

HistoryEntry readHistory(const QSqlRecord &rec)
{
    HistoryEntry h;
    h.id = rec.value(QStringLiteral("id")).toLongLong();
    h.bookId = rec.value(QStringLiteral("book_id")).toLongLong();
    h.startedAt = rec.value(QStringLiteral("started_at")).toLongLong();
    h.endedAt = rec.value(QStringLiteral("ended_at")).toLongLong();
    h.durationSeconds = rec.value(QStringLiteral("duration_seconds")).toLongLong();
    h.detail = rec.value(QStringLiteral("detail")).toString();
    h.percent = rec.value(QStringLiteral("percent")).toDouble();
    return h;
}

} // namespace

ReadingDao::ReadingDao(Database &database)
    : m_db(database)
{
}

bool ReadingDao::saveProgress(const ReadingProgress &progress, QString *error)
{
    if (progress.bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO reading_progress "
        "  (book_id, file_id, chapter_id, page_index, page_count, chapter_index, position, percent, finished, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(book_id) DO UPDATE SET "
        "  file_id = excluded.file_id, chapter_id = excluded.chapter_id, page_index = excluded.page_index, "
        "  page_count = excluded.page_count, chapter_index = excluded.chapter_index, position = excluded.position, "
        "  percent = excluded.percent, finished = excluded.finished, updated_at = excluded.updated_at"));
    q.addBindValue(progress.bookId);
    q.addBindValue(DaoUtil::nullableId(progress.fileId));
    q.addBindValue(DaoUtil::nullableId(progress.chapterId));
    q.addBindValue(progress.pageIndex);
    q.addBindValue(progress.pageCount);
    q.addBindValue(progress.chapterIndex);
    q.addBindValue(progress.position);
    q.addBindValue(progress.percent);
    q.addBindValue(progress.finished ? 1 : 0);
    q.addBindValue(progress.updatedAt > 0 ? progress.updatedAt : DaoUtil::now());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

std::optional<ReadingProgress> ReadingDao::progressFor(qint64 bookId, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT * FROM reading_progress WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    return readProgress(q.record());
}

bool ReadingDao::clearProgress(qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM reading_progress WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

QString ReadingDao::comicModeFor(qint64 bookId, QString *error) const
{
    if (bookId <= 0)
        return QString();
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT mode FROM book_comic_modes WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return QString();
    }
    if (!q.next())
        return QString();
    const QString mode = q.value(0).toString();
    if (mode == QLatin1String("single") || mode == QLatin1String("double") || mode == QLatin1String("scroll"))
        return mode;
    return QString();
}

bool ReadingDao::saveComicMode(qint64 bookId, const QString &mode, QString *error)
{
    if (bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return false;
    }
    const QString clean = mode.trimmed();
    if (clean != QLatin1String("single") && clean != QLatin1String("double") && clean != QLatin1String("scroll")) {
        DaoUtil::setError(error, QStringLiteral("无效的阅读模式: %1").arg(mode));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO book_comic_modes (book_id, mode, updated_at) VALUES (?, ?, ?) "
        "ON CONFLICT(book_id) DO UPDATE SET mode = excluded.mode, updated_at = excluded.updated_at"));
    q.addBindValue(bookId);
    q.addBindValue(clean);
    q.addBindValue(DaoUtil::now());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

QSet<int> ReadingDao::adPages(qint64 bookId, QString *error) const
{
    QSet<int> out;
    if (bookId <= 0)
        return out;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT page_index FROM ad_pages WHERE book_id = ? ORDER BY page_index"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return out;
    }
    while (q.next()) {
        const int page = q.value(0).toInt();
        if (page >= 0)
            out.insert(page);
    }
    return out;
}

bool ReadingDao::setAdPage(qint64 bookId, int pageIndex, bool isAd, QString *error)
{
    if (bookId <= 0 || pageIndex < 0) {
        DaoUtil::setError(error, QStringLiteral("无效的广告页参数"));
        return false;
    }
    QSqlQuery q(m_db.db());
    if (isAd) {
        q.prepare(QStringLiteral(
            "INSERT INTO ad_pages (book_id, page_index, created_at) VALUES (?, ?, ?) "
            "ON CONFLICT(book_id, page_index) DO NOTHING"));
        q.addBindValue(bookId);
        q.addBindValue(pageIndex);
        q.addBindValue(DaoUtil::now());
    } else {
        q.prepare(QStringLiteral("DELETE FROM ad_pages WHERE book_id = ? AND page_index = ?"));
        q.addBindValue(bookId);
        q.addBindValue(pageIndex);
    }
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

bool ReadingDao::clearAdPages(qint64 bookId, QString *error)
{
    if (bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return false;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM ad_pages WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

qint64 ReadingDao::addHistory(const HistoryEntry &entry, QString *error)
{
    if (entry.bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return -1;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO reading_history (book_id, started_at, ended_at, duration_seconds, detail, percent) "
        "VALUES (?, ?, ?, ?, ?, ?)"));
    q.addBindValue(entry.bookId);
    q.addBindValue(entry.startedAt);
    q.addBindValue(entry.endedAt);
    q.addBindValue(entry.durationSeconds);
    q.addBindValue(DaoUtil::text(entry.detail));
    q.addBindValue(entry.percent);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

QList<HistoryItem> ReadingDao::recentHistory(int limit, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT h.*, b.title AS book_title, b.type AS book_type "
        "FROM reading_history h JOIN books b ON b.id = h.book_id "
        "ORDER BY h.started_at DESC, h.id DESC LIMIT ?"));
    q.addBindValue(qMax(1, limit));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<HistoryItem> result;
    while (q.next()) {
        const QSqlRecord rec = q.record();
        HistoryItem item;
        item.entry = readHistory(rec);
        item.bookTitle = rec.value(QStringLiteral("book_title")).toString();
        item.bookType = bookTypeFromString(rec.value(QStringLiteral("book_type")).toString());
        result.append(item);
    }
    return result;
}

QList<HistoryEntry> ReadingDao::historyForBook(qint64 bookId, int limit, QString *error) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "SELECT * FROM reading_history WHERE book_id = ? ORDER BY started_at DESC, id DESC LIMIT ?"));
    q.addBindValue(bookId);
    q.addBindValue(qMax(1, limit));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<HistoryEntry> result;
    while (q.next())
        result.append(readHistory(q.record()));
    return result;
}

qint64 ReadingDao::totalDurationSeconds(qint64 since, QString *error) const
{
    return totalDurationSecondsFor(since, std::nullopt, error);
}

qint64 ReadingDao::totalDurationSecondsFor(qint64 since, std::optional<BookType> type,
                                           QString *error) const
{
    QSqlQuery q(m_db.db());
    QString sql = QStringLiteral("SELECT COALESCE(SUM(h.duration_seconds), 0) "
                                 "FROM reading_history h ");
    if (type.has_value())
        sql += QStringLiteral("JOIN books b ON b.id = h.book_id ");
    sql += QStringLiteral("WHERE h.started_at >= ?");
    if (type.has_value())
        sql += QStringLiteral(" AND b.type = ?");
    q.prepare(sql);
    q.addBindValue(since);
    if (type.has_value())
        q.addBindValue(toDbString(*type));
    if (!q.exec() || !q.next()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.value(0).toLongLong();
}

int ReadingDao::historyCount(qint64 since, QString *error) const
{
    return historyCountFor(since, std::nullopt, error);
}

int ReadingDao::historyCountFor(qint64 since, std::optional<BookType> type,
                                QString *error) const
{
    QSqlQuery q(m_db.db());
    QString sql = QStringLiteral("SELECT COUNT(*) FROM reading_history h ");
    if (type.has_value())
        sql += QStringLiteral("JOIN books b ON b.id = h.book_id ");
    sql += QStringLiteral("WHERE h.started_at >= ?");
    if (type.has_value())
        sql += QStringLiteral(" AND b.type = ?");
    q.prepare(sql);
    q.addBindValue(since);
    if (type.has_value())
        q.addBindValue(toDbString(*type));
    if (!q.exec() || !q.next()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.value(0).toInt();
}

QList<DailyReadingStat> ReadingDao::durationByDay(qint64 since, QString *error) const
{
    return durationByDayFor(since, std::nullopt, error);
}

QList<DailyReadingStat> ReadingDao::durationByDayFor(qint64 since, std::optional<BookType> type,
                                                     QString *error) const
{
    return durationByDayRangeFor(since, 0, type, error);
}

QList<DailyReadingStat> ReadingDao::durationByDayRangeFor(qint64 since, qint64 until,
                                                          std::optional<BookType> type,
                                                          QString *error) const
{
    // 按本机时区的自然日聚合（SQLite 的 'localtime' 修饰符）
    QSqlQuery q(m_db.db());
    QString sql = QStringLiteral(
        "SELECT strftime('%Y-%m-%d', h.started_at, 'unixepoch', 'localtime') AS day, "
        "       SUM(h.duration_seconds) AS seconds, COUNT(*) AS sessions "
        "FROM reading_history h ");
    if (type.has_value())
        sql += QStringLiteral("JOIN books b ON b.id = h.book_id ");
    sql += QStringLiteral("WHERE h.started_at >= ?");
    if (until > 0)
        sql += QStringLiteral(" AND h.started_at < ?");
    if (type.has_value())
        sql += QStringLiteral(" AND b.type = ?");
    sql += QStringLiteral(" GROUP BY day ORDER BY day ASC");
    q.prepare(sql);
    q.addBindValue(since);
    if (until > 0)
        q.addBindValue(until);
    if (type.has_value())
        q.addBindValue(toDbString(*type));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<DailyReadingStat> result;
    while (q.next()) {
        DailyReadingStat s;
        s.day = q.value(0).toString();
        s.seconds = q.value(1).toLongLong();
        s.sessions = q.value(2).toInt();
        result.append(s);
    }
    return result;
}

QVector<qint64> ReadingDao::durationByHourFor(qint64 since, qint64 until,
                                              std::optional<BookType> type, QString *error) const
{
    QVector<qint64> result(24, 0);
    QSqlQuery q(m_db.db());
    QString sql = QStringLiteral(
        "SELECT CAST(strftime('%H', h.started_at, 'unixepoch', 'localtime') AS INTEGER) AS hr, "
        "       SUM(h.duration_seconds) AS seconds "
        "FROM reading_history h ");
    if (type.has_value())
        sql += QStringLiteral("JOIN books b ON b.id = h.book_id ");
    sql += QStringLiteral("WHERE h.started_at >= ?");
    if (until > 0)
        sql += QStringLiteral(" AND h.started_at < ?");
    if (type.has_value())
        sql += QStringLiteral(" AND b.type = ?");
    sql += QStringLiteral(" GROUP BY hr");
    q.prepare(sql);
    q.addBindValue(since);
    if (until > 0)
        q.addBindValue(until);
    if (type.has_value())
        q.addBindValue(toDbString(*type));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return result;
    }
    while (q.next()) {
        const int hour = q.value(0).toInt();
        if (hour >= 0 && hour < 24)
            result[hour] += q.value(1).toLongLong();
    }
    return result;
}

QList<ReadingBookStat> ReadingDao::topBooksFor(qint64 since, qint64 until,
                                               std::optional<BookType> type, int limit,
                                               QString *error) const
{
    QSqlQuery q(m_db.db());
    QString sql = QStringLiteral(
        "SELECT h.book_id AS book_id, b.title AS title, b.type AS type, "
        "       SUM(h.duration_seconds) AS seconds, COUNT(*) AS sessions "
        "FROM reading_history h JOIN books b ON b.id = h.book_id "
        "WHERE h.started_at >= ?");
    if (until > 0)
        sql += QStringLiteral(" AND h.started_at < ?");
    if (type.has_value())
        sql += QStringLiteral(" AND b.type = ?");
    sql += QStringLiteral(" GROUP BY h.book_id "
                          " ORDER BY seconds DESC, sessions DESC, h.book_id ASC LIMIT ?");
    q.prepare(sql);
    q.addBindValue(since);
    if (until > 0)
        q.addBindValue(until);
    if (type.has_value())
        q.addBindValue(toDbString(*type));
    q.addBindValue(qMax(1, limit));
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<ReadingBookStat> result;
    while (q.next()) {
        ReadingBookStat s;
        s.bookId = q.value(0).toLongLong();
        s.title = q.value(1).toString();
        s.type = bookTypeFromString(q.value(2).toString());
        s.seconds = q.value(3).toLongLong();
        s.sessions = q.value(4).toInt();
        result.append(s);
    }
    return result;
}

int ReadingDao::pruneHistory(int keep, QString *error)
{
    if (keep < 0)
        keep = 0;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "DELETE FROM reading_history WHERE id NOT IN ("
        "  SELECT id FROM reading_history ORDER BY started_at DESC, id DESC LIMIT ?)"));
    q.addBindValue(keep);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return -1;
    }
    return q.numRowsAffected();
}

bool ReadingDao::addToReadingList(qint64 bookId, QString *error)
{
    if (bookId <= 0) {
        DaoUtil::setError(error, QStringLiteral("无效的 book_id"));
        return false;
    }
    // sort_order 放到末尾：当前最大值 + 1；已经在清单里则不重复添加（保持原顺序）
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral(
        "INSERT INTO reading_list (book_id, sort_order, added_at) "
        "VALUES (?, (SELECT COALESCE(MAX(sort_order), -1) + 1 FROM reading_list), ?) "
        "ON CONFLICT(book_id) DO NOTHING"));
    q.addBindValue(bookId);
    q.addBindValue(DaoUtil::now());
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return true;
}

bool ReadingDao::removeFromReadingList(qint64 bookId, QString *error)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM reading_list WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool ReadingDao::isInReadingList(qint64 bookId, QString *error) const
{
    if (bookId <= 0)
        return false;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT 1 FROM reading_list WHERE book_id = ? LIMIT 1"));
    q.addBindValue(bookId);
    if (!q.exec()) {
        DaoUtil::setError(error, q);
        return false;
    }
    return q.next();
}

QList<ReadingListItem> ReadingDao::readingList(QString *error) const
{
    QSqlQuery q(m_db.db());
    if (!q.exec(QStringLiteral("SELECT book_id, sort_order, added_at FROM reading_list ORDER BY sort_order ASC, added_at ASC"))) {
        DaoUtil::setError(error, q);
        return {};
    }
    QList<ReadingListItem> result;
    while (q.next()) {
        ReadingListItem item;
        item.bookId = q.value(0).toLongLong();
        item.sortOrder = q.value(1).toInt();
        item.addedAt = q.value(2).toLongLong();
        result.append(item);
    }
    return result;
}

bool ReadingDao::reorderReadingList(const QList<qint64> &bookIdsInOrder, QString *error)
{
    QSqlDatabase d = m_db.db();
    if (!d.transaction()) {
        DaoUtil::setError(error, QStringLiteral("开启事务失败: %1").arg(d.lastError().text()));
        return false;
    }
    QSqlQuery q(d);
    if (!q.prepare(QStringLiteral("UPDATE reading_list SET sort_order = ? WHERE book_id = ?"))) {
        DaoUtil::setError(error, q);
        d.rollback();
        return false;
    }
    for (int i = 0; i < bookIdsInOrder.size(); ++i) {
        q.bindValue(0, i);
        q.bindValue(1, bookIdsInOrder[i]);
        if (!q.exec()) {
            DaoUtil::setError(error, q);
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
