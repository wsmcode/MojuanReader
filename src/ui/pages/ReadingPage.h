#pragma once

#include "data/Models.h"

#include <QList>
#include <QScrollArea>
#include <QString>

#include <optional>

class Database;
class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * “阅读”页面（启动页，第 10 步接真实数据）：
 *  - 顶部类型筛选（全部 / 漫画 / 小说）：对继续阅读、待读清单、阅读历史、阅读统计同时生效
 *  - 继续阅读：来自 reading_progress + books，最近读过的在前，最多 6 张卡片；
 *             点击卡片先打开简介页（阅读窗口在第 11 步接入）
 *  - 待读清单：来自 reading_list + books，可在行右侧点 × 移出；添加走简介页「加入待读」或顶部「添加待读」
 *  - 阅读历史：来自 reading_history 联表 books，显示最近 6 条时间轴事件
 *  - 阅读统计：来自 reading_history 聚合，今日 / 近 7 天 / 累计时长 / 阅读次数 + 近 14 天柱状图
 * 数据全部通过 BookDao / ReadingDao 读取，不使用占位假数据；没有记录时显示空状态与下一步提示。
 * 页面本身是一个滚动区：内容滚动时会从毛玻璃标题栏 / 工具栏下方穿过。
 */
class ReadingPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit ReadingPage(Database *database, QWidget *parent = nullptr);

    std::optional<BookType> typeFilter() const { return m_typeFilter; }
    void setTypeFilter(std::optional<BookType> type);

    // 顶部工具栏「继续阅读」用：打开筛选范围内最近读过的书的简介；没有记录返回 false
    bool openMostRecent();

public slots:
    void reload();
    void reloadKeepingScroll();

signals:
    void bookOpenRequested(qint64 bookId);   // 请求打开简介页（第 9 步起也保留：书架页点击卡片用）
    void readRequested(qint64 bookId);       // 请求打开独立阅读窗口：继续阅读卡片 / 待读行 / 历史行 / 顶部「继续阅读」
    void messageRequested(const QString &text);
    void contentChanged();
    void shelfRequested();

private:
    struct ContinueEntry
    {
        BookSummary summary;
        ReadingProgress progress;
    };

    struct ReadingListEntry
    {
        Book book;
        ReadingProgress progress;
        bool hasProgress = false;
    };

    void rebuild();
    QList<ContinueEntry> queryContinue(QString *error) const;
    QList<ReadingListEntry> queryReadingList(QString *error) const;
    QList<HistoryItem> queryHistory(QString *error) const;

    void buildContinueSection(const QList<ContinueEntry> &entries, const QString &error);
    void buildListsRow(const QList<ReadingListEntry> &list, const QString &listError,
                       const QList<HistoryItem> &history, const QString &historyError);
    void buildStatsSection(const QList<DailyReadingStat> &daily, qint64 todaySeconds,
                           qint64 last7Seconds, qint64 totalSeconds, int sessionCount,
                           const QString &error);

    QWidget *makeErrorCard(const QString &title, const QString &hint, QWidget *parent) const;

    Database *m_database = nullptr;
    std::optional<BookType> m_typeFilter;

    QList<QPushButton *> m_filterChips;
    QWidget *m_bodyHost = nullptr;
    QVBoxLayout *m_bodyLayout = nullptr;
};
