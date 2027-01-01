#pragma once

#include "data/Models.h"

#include <QDate>
#include <QHash>
#include <QList>
#include <QScrollArea>
#include <QString>
#include <QVector>

#include <optional>

class Database;
class QBoxLayout;
class QFrame;
class QLabel;
class QPushButton;
class QResizeEvent;
class QVBoxLayout;
class QWidget;

/**
 * “阅读”页面（启动页，第 10 步接真实数据）：
 *  - 顶部类型筛选（全部 / 漫画 / 小说）：对继续阅读、待读清单、阅读历史、阅读统计同时生效
 *  - 继续阅读：来自 reading_progress + books，最近读过的在前，最多 6 张卡片；
 *             点击卡片先打开简介页（阅读窗口在第 11 步接入）
 *  - 待读清单：来自 reading_list + books，可在行右侧点 × 移出；按住行拖动调整顺序（保存到 reading_list.sort_order）；
 *  - 阅读历史：来自 reading_history 联表 books，显示最近 6 条时间轴事件
 *  - 阅读统计：今日 / 近 7 天 / 累计时长 / 阅读次数 + 近 14 天柱状图 + 近 12 个月阅读热力图 + 24 小时时段分布 + 可翻页月报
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

    // 第 21 步快捷键 Alt+W：把筛选范围内最近读过的书加入待读清单
    bool addMostRecentToReadingList();

public slots:
    void reload();
    void reloadKeepingScroll();

signals:
    void bookOpenRequested(qint64 bookId);   // 请求打开简介页（第 9 步起也保留：书架页点击卡片用）
    void readRequested(qint64 bookId);       // 请求打开独立阅读窗口：继续阅读卡片 / 待读行 / 历史行 / 顶部「继续阅读」
    void messageRequested(const QString &text);
    void contentChanged();
    void shelfRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;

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

    struct StatsData
    {
        QList<DailyReadingStat> daily14;
        QHash<QDate, qint64> heatmap;
        QDate heatStart;
        QDate heatEnd;
        QVector<qint64> hours;
        QList<DailyReadingStat> monthDaily;
        QList<ReadingBookStat> monthTop;
        QDate monthStart;
        qint64 todaySeconds = 0;
        qint64 last7Seconds = 0;
        qint64 totalSeconds = 0;
        int sessionCount = 0;
    };

    void rebuild();
    QList<ContinueEntry> queryContinue(QString *error) const;
    QList<ReadingListEntry> queryReadingList(QString *error) const;
    QList<HistoryItem> queryHistory(QString *error) const;

    void buildContinueSection(const QList<ContinueEntry> &entries, const QString &error);
    void buildListsRow(const QList<ReadingListEntry> &list, const QString &listError,
                       const QList<HistoryItem> &history, const QString &historyError);
    void buildStatsSection(const StatsData &stats, const QString &error);
    // 第 21 步响应式：阅读统计底部「时段分布 + 月报」在窄窗口时从左右两栏切为上下堆叠
    void updateStatsResponsive();

    QWidget *makeErrorCard(const QString &title, const QString &hint, QWidget *parent) const;

    Database *m_database = nullptr;
    std::optional<BookType> m_typeFilter;
    QDate m_reportMonth;        // 月报当前查看月份（该月 1 号）
    bool m_listExpanded = false; // 待读清单是否展开全部

    QList<QPushButton *> m_filterChips;
    QWidget *m_bodyHost = nullptr;
    QVBoxLayout *m_bodyLayout = nullptr;
    QBoxLayout *m_statsBottomRow = nullptr;   // 指向当前统计页底部两栏布局（重建页面时失效置空）
    bool m_statsStacked = false;
};
