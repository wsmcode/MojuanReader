#pragma once

#include "Models.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QVector>

#include <optional>

class Database;

/**
 * 阅读状态 DAO（三块相关数据放在一起）：
 *  - 阅读进度：每本一条，saveProgress 用 UPSERT（有则更新、无则插入）
 *  - 阅读历史：每次阅读一条事件，另提供最近历史（联表带出书名/类型）、时长统计、按天聚合、裁剪
 *  - 待读清单：加入 / 移除 / 列表 / 拖拽后重排
 */
class ReadingDao
{
public:
    explicit ReadingDao(Database &database);

    // ---- 进度 ----
    bool saveProgress(const ReadingProgress &progress, QString *error = nullptr);
    std::optional<ReadingProgress> progressFor(qint64 bookId, QString *error = nullptr) const;
    bool clearProgress(qint64 bookId, QString *error = nullptr);

    // ---- 每本漫画的阅读模式记忆（schema v2：book_comic_modes）----
    // 返回 "single" / "double" / "scroll"；没有记录或非法值返回空串（调用方回退到全局默认）
    QString comicModeFor(qint64 bookId, QString *error = nullptr) const;
    bool saveComicMode(qint64 bookId, const QString &mode, QString *error = nullptr);

    // ---- 广告页标记（schema v9：ad_pages）----
    // 返回这本书所有被标为广告页的整本页号（0 起）
    QSet<int> adPages(qint64 bookId, QString *error = nullptr) const;
    bool setAdPage(qint64 bookId, int pageIndex, bool isAd, QString *error = nullptr);
    bool clearAdPages(qint64 bookId, QString *error = nullptr);

    // ---- 历史 ----
    qint64 addHistory(const HistoryEntry &entry, QString *error = nullptr);
    QList<HistoryItem> recentHistory(int limit = 50, QString *error = nullptr) const;
    QList<HistoryEntry> historyForBook(qint64 bookId, int limit = 50, QString *error = nullptr) const;
    qint64 totalDurationSeconds(qint64 since = 0, QString *error = nullptr) const;
    int historyCount(qint64 since = 0, QString *error = nullptr) const;
    QList<DailyReadingStat> durationByDay(qint64 since = 0, QString *error = nullptr) const;
    // 按书籍类型筛选的统计版本（nullopt = 漫画 + 小说都算）
    qint64 totalDurationSecondsFor(qint64 since, std::optional<BookType> type,
                                   QString *error = nullptr) const;
    int historyCountFor(qint64 since, std::optional<BookType> type,
                        QString *error = nullptr) const;
    QList<DailyReadingStat> durationByDayFor(qint64 since, std::optional<BookType> type,
                                             QString *error = nullptr) const;
    // 带结束时间的按天聚合（[since, until)；until <= 0 表示不设上界），月报 / 热力图用
    QList<DailyReadingStat> durationByDayRangeFor(qint64 since, qint64 until,
                                                  std::optional<BookType> type,
                                                  QString *error = nullptr) const;
    // 按本地小时的阅读时长分布：返回 24 个槽位（0 点 ~ 23 点），按 duration_seconds 汇总
    QVector<qint64> durationByHourFor(qint64 since, qint64 until, std::optional<BookType> type,
                                      QString *error = nullptr) const;
    // 指定时间范围内阅读时长最高的书（月报“常读作品”用）
    QList<ReadingBookStat> topBooksFor(qint64 since, qint64 until, std::optional<BookType> type,
                                       int limit = 5, QString *error = nullptr) const;
    int pruneHistory(int keep, QString *error = nullptr);

    // ---- 待读清单 ----
    bool addToReadingList(qint64 bookId, QString *error = nullptr);
    bool removeFromReadingList(qint64 bookId, QString *error = nullptr);
    bool isInReadingList(qint64 bookId, QString *error = nullptr) const;
    QList<ReadingListItem> readingList(QString *error = nullptr) const;
    bool reorderReadingList(const QList<qint64> &bookIdsInOrder, QString *error = nullptr);

private:
    Database &m_db;
};
