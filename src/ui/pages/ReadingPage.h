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
 * “阅读”页面（启动页，第 10 步接真实数据，第 12 步重做 UI）：
 *  - 顶部类型筛选（全部 / 漫画 / 小说）：对整页内容生效
 *  - 主位「继续阅读」：最近读过的书单独放大展示（大封面 + 书名 + 进度条 + 继续阅读 / 查看简介），
 *             没有在读的书时显示一个安静的空状态
 *  - 「在读」：其余有进度的书，横向小封面条，点击直接打开阅读窗口
 *  - 「待读清单」：来自 reading_list + books，行尾 × 移出
 *  - 「阅读记录」：来自 reading_history，最近几条时间轴
 *  - 页脚一行阅读统计（今日 / 近 7 天 / 累计 / 次数），不做仪表盘
 * 数据全部通过 BookDao / ReadingDao 读取，不使用占位假数据。
 * 页面本身是一个滚动区：内容滚动时会从毛玻璃标题栏 / 工具栏下方穿过。
 */
class ReadingPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit ReadingPage(Database *database, QWidget *parent = nullptr);

    std::optional<BookType> typeFilter() const { return m_typeFilter; }
    void setTypeFilter(std::optional<BookType> type);

    // 顶部工具栏「继续阅读」用：打开筛选范围内最近读过的书；没有记录返回 false
    bool openMostRecent();

public slots:
    void reload();
    void reloadKeepingScroll();

signals:
    void bookOpenRequested(qint64 bookId);   // 请求打开简介页（书架页点击卡片也复用）
    void readRequested(qint64 bookId);       // 请求打开独立阅读窗口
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

    void buildHero(const QList<ContinueEntry> &entries, const QString &error);
    void buildHeroEmpty();
    void buildInProgress(const QList<ContinueEntry> &rest);
    void buildListsRow(const QList<ReadingListEntry> &list, const QString &listError,
                       const QList<HistoryItem> &history, const QString &historyError);
    void buildStatsFooter(qint64 todaySeconds, qint64 last7Seconds, qint64 totalSeconds,
                          int sessionCount, const QString &error);

    QWidget *makeErrorCard(const QString &title, const QString &hint, QWidget *parent) const;

    Database *m_database = nullptr;
    std::optional<BookType> m_typeFilter;

    QList<QPushButton *> m_filterChips;
    QWidget *m_bodyHost = nullptr;
    QVBoxLayout *m_bodyLayout = nullptr;
};
