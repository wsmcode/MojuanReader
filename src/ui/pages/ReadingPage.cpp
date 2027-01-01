#include "ReadingPage.h"

#include "../CoverPlaceholder.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include "data/BookDao.h"
#include "data/Database.h"
#include "data/ReadingDao.h"

#include <QDate>
#include <QDateTime>
#include <QEnterEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSize>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// 顶部留白：标题栏 + 工具栏的高度，再空 20px，让第一屏内容正好落在工具栏下面
constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kContinueColumns = 3;
constexpr int kMaxContinueCards = 6;
constexpr int kMaxListRows = 6;
constexpr int kMaxHistoryRows = 6;
constexpr int kChartDays = 14;

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(objectName);
    return label;
}

QString typeText(BookType type)
{
    return type == BookType::Novel ? QStringLiteral("小说") : QStringLiteral("漫画");
}

QString typeBadgeObject(bool novel)
{
    return novel ? QStringLiteral("TypeBadge") : QStringLiteral("TypeBadgeMuted");
}

QLabel *makeTypeBadge(BookType type, QWidget *parent)
{
    auto *badge = makeLabel(typeText(type), typeBadgeObject(type == BookType::Novel), parent);
    badge->setAlignment(Qt::AlignCenter);
    badge->setFixedHeight(20);
    badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    return badge;
}

void makeMouseTransparent(QWidget *w)
{
    w->setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

/** 递归清空布局：子布局和里面的控件都要一起删掉（hide + deleteLater 避免信号栈里立刻析构） */
void clearLayout(QLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QLayout *child = item->layout()) {
            clearLayout(child);
            delete child;
        } else {
            if (QWidget *w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
    }
}

QString formatDurationShort(qint64 seconds)
{
    if (seconds <= 0)
        return QStringLiteral("0 分钟");
    if (seconds < 60)
        return QStringLiteral("%1 秒").arg(seconds);
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return QStringLiteral("%1 分钟").arg(minutes);
    const qint64 hours = minutes / 60;
    const qint64 rest = minutes % 60;
    return rest > 0 ? QStringLiteral("%1 小时 %2 分").arg(hours).arg(rest)
                    : QStringLiteral("%1 小时").arg(hours);
}

QString formatHistoryTime(qint64 secs)
{
    if (secs <= 0)
        return QStringLiteral("—");
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(secs);
    const QDate date = dt.date();
    const QDate today = QDate::currentDate();
    if (date == today)
        return QStringLiteral("今天 %1").arg(dt.toString(QStringLiteral("HH:mm")));
    if (date == today.addDays(-1))
        return QStringLiteral("昨天 %1").arg(dt.toString(QStringLiteral("HH:mm")));
    if (date.year() == today.year())
        return dt.toString(QStringLiteral("M 月 d 日 HH:mm"));
    return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString continueMeta(const Book &book, const ReadingProgress &p)
{
    const int pct = qBound(0, qRound(p.percent), 100);
    if (p.finished)
        return QStringLiteral("已读完 · 100%");
    if (book.type == BookType::Novel) {
        if (p.chapterIndex > 0)
            return QStringLiteral("第 %1 章 · 已读 %2%").arg(p.chapterIndex + 1).arg(pct);
        return QStringLiteral("已读 %1%").arg(pct);
    }
    if (p.pageCount > 0) {
        const int current = qBound(1, p.pageIndex + 1, p.pageCount);
        if (p.chapterIndex > 0)
            return QStringLiteral("第 %1 集 · 第 %2 / %3 页 · 已读 %4%")
                    .arg(p.chapterIndex + 1).arg(current).arg(p.pageCount).arg(pct);
        return QStringLiteral("第 %1 / %2 页 · 已读 %3%").arg(current).arg(p.pageCount).arg(pct);
    }
    return QStringLiteral("已读 %1%").arg(pct);
}

QString readingListMeta(BookType type, bool hasProgress, const ReadingProgress &progress)
{
    QString state;
    if (!hasProgress) {
        state = QStringLiteral("未开始");
    } else if (progress.finished) {
        state = QStringLiteral("已读完");
    } else {
        const int pct = qBound(0, qRound(progress.percent), 100);
        const bool started = pct > 0 || progress.pageIndex > 0 || progress.chapterIndex > 0;
        state = started ? QStringLiteral("已读 %1%").arg(pct) : QStringLiteral("未开始");
    }
    return QStringLiteral("%1 · %2").arg(typeText(type), state);
}

CoverPlaceholder *makeBookCover(const Book &book, QWidget *parent, const QSize &size)
{
    auto *cover = new CoverPlaceholder(book.title, parent);
    cover->setFixedSize(size);
    if (!book.coverPath.isEmpty()) {
        const QPixmap pixmap(book.coverPath);
        if (!pixmap.isNull())
            cover->setCoverPixmap(pixmap);
    }
    makeMouseTransparent(cover);
    return cover;
}

/** 单行标题：右侧自动省略，完整文字放 tooltip */
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(const QString &text, QWidget *parent = nullptr)
        : QLabel(text, parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setPen(palette().color(QPalette::WindowText));
        p.setFont(font());
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter,
                   fontMetrics().elidedText(text(), Qt::ElideRight, width()));
    }
};

/** 可点击卡片 / 行：悬停时自己画一层很淡的暖色，不依赖 QSS :hover（透明分层窗口下更稳） */
class ClickableCard : public QFrame
{
    Q_OBJECT
public:
    explicit ClickableCard(qint64 bookId, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_bookId(bookId)
    {
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::PointingHandCursor);
    }

signals:
    void clicked(qint64 bookId);

protected:
    void enterEvent(QEnterEvent *event) override
    {
        m_hovered = true;
        update();
        QFrame::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hovered = false;
        update();
        QFrame::leaveEvent(event);
    }

    void paintEvent(QPaintEvent *event) override
    {
        QFrame::paintEvent(event);
        if (!m_hovered)
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(154, 95, 47, 16));
        p.drawRoundedRect(rect(), 8, 8);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
            emit clicked(m_bookId);
        QFrame::mouseReleaseEvent(event);
    }

private:
    qint64 m_bookId = 0;
    bool m_hovered = false;
};

} // namespace

ReadingPage::ReadingPage(Database *database, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
{
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    viewport()->setObjectName(QStringLiteral("PageViewport"));
    viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));

    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);

    auto *root = new QVBoxLayout(canvas);
    root->setContentsMargins(34, kContentTop, 34, 40);
    root->setSpacing(16);

    // ---------- 页头：标题 + 副标题 + 类型筛选 ----------
    auto *header = new QHBoxLayout;
    header->setSpacing(12);

    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(QStringLiteral("阅读"), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(QStringLiteral("继续上次的进度 · 漫画和小说都在同一个阅读空间里"),
                                  QStringLiteral("PageSub"), canvas));
    header->addLayout(titleCol);
    header->addStretch(1);

    auto *chips = new QWidget(canvas);
    auto *chipLay = new QHBoxLayout(chips);
    chipLay->setContentsMargins(0, 0, 0, 0);
    chipLay->setSpacing(2);
    struct ChipDef { QString label; std::optional<BookType> type; };
    const QList<ChipDef> chipDefs = {
        { QStringLiteral("全部"), std::nullopt },
        { QStringLiteral("漫画"), BookType::Comic },
        { QStringLiteral("小说"), BookType::Novel },
    };
    for (const ChipDef &def : chipDefs) {
        auto *chip = new QPushButton(def.label, chips);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setAutoExclusive(true);
        chip->setChecked(def.type == m_typeFilter);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        const std::optional<BookType> type = def.type;
        connect(chip, &QPushButton::clicked, this, [this, type] { setTypeFilter(type); });
        chipLay->addWidget(chip);
        m_filterChips.append(chip);
    }
    header->addWidget(chips, 0, Qt::AlignVCenter);
    root->addLayout(header);

    // 下面四块内容在 reload() 时整体重建，占位内容已经去掉
    m_bodyHost = new QWidget(canvas);
    m_bodyHost->setObjectName(QStringLiteral("PageCanvas"));
    m_bodyLayout = new QVBoxLayout(m_bodyHost);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(16);
    root->addWidget(m_bodyHost);
    root->addStretch(1);

    reload();
}

void ReadingPage::setTypeFilter(std::optional<BookType> type)
{
    if (m_typeFilter == type)
        return;
    m_typeFilter = type;
    for (int i = 0; i < m_filterChips.size(); ++i) {
        const std::optional<BookType> chipType = (i == 0) ? std::optional<BookType>()
                                                          : (i == 1 ? std::optional<BookType>(BookType::Comic)
                                                                    : std::optional<BookType>(BookType::Novel));
        m_filterChips.at(i)->setChecked(chipType == type);
    }
    reload();
}

bool ReadingPage::openMostRecent()
{
    QString error;
    const QList<ContinueEntry> entries = queryContinue(&error);
    if (entries.isEmpty())
        return false;
    emit readRequested(entries.first().summary.book.id);
    return true;
}

void ReadingPage::reloadKeepingScroll()
{
    const int pos = verticalScrollBar()->value();
    reload();
    QTimer::singleShot(0, this, [this, pos] { verticalScrollBar()->setValue(pos); });
}

QList<ReadingPage::ContinueEntry> ReadingPage::queryContinue(QString *error) const
{
    QList<ContinueEntry> entries;
    if (!m_database || !m_database->isOpen()) {
        if (error)
            *error = QStringLiteral("书库数据库未打开");
        return entries;
    }

    // 按最近阅读倒序，没读过的排在后面（lastReadAt == 0），直接跳过
    ShelfQuery query;
    query.type = m_typeFilter;
    query.sort = ShelfQuery::Sort::LastReadDesc;
    const QList<BookSummary> summaries = BookDao(*m_database).list(query, error);
    if (error && !error->isEmpty())
        return entries;

    ReadingDao reading(*m_database);
    for (const BookSummary &summary : summaries) {
        if (summary.lastReadAt <= 0)
            continue;
        const std::optional<ReadingProgress> progress = reading.progressFor(summary.book.id);
        if (!progress)
            continue;
        ContinueEntry entry;
        entry.summary = summary;
        entry.progress = *progress;
        entries.append(entry);
        if (entries.size() >= kMaxContinueCards)
            break;
    }
    return entries;
}

QList<ReadingPage::ReadingListEntry> ReadingPage::queryReadingList(QString *error) const
{
    QList<ReadingListEntry> entries;
    if (!m_database || !m_database->isOpen()) {
        if (error)
            *error = QStringLiteral("书库数据库未打开");
        return entries;
    }

    ReadingDao reading(*m_database);
    const QList<ReadingListItem> items = reading.readingList(error);
    if (error && !error->isEmpty())
        return entries;

    BookDao books(*m_database);
    for (const ReadingListItem &item : items) {
        const std::optional<Book> book = books.findById(item.bookId);
        if (!book)
            continue;
        if (m_typeFilter.has_value() && book->type != *m_typeFilter)
            continue;
        ReadingListEntry entry;
        entry.book = *book;
        if (const std::optional<ReadingProgress> progress = reading.progressFor(item.bookId)) {
            entry.progress = *progress;
            entry.hasProgress = true;
        }
        entries.append(entry);
    }
    return entries;
}

QList<HistoryItem> ReadingPage::queryHistory(QString *error) const
{
    QList<HistoryItem> items;
    if (!m_database || !m_database->isOpen()) {
        if (error)
            *error = QStringLiteral("书库数据库未打开");
        return items;
    }

    const QList<HistoryItem> recent = ReadingDao(*m_database).recentHistory(50, error);
    if (error && !error->isEmpty())
        return items;
    for (const HistoryItem &item : recent) {
        if (m_typeFilter.has_value() && item.bookType != *m_typeFilter)
            continue;
        items.append(item);
    }
    return items;
}

void ReadingPage::reload()
{
    if (!m_bodyHost || !m_bodyLayout)
        return;

    clearLayout(m_bodyLayout);

    if (!m_database || !m_database->isOpen()) {
        m_bodyLayout->addWidget(makeErrorCard(QStringLiteral("阅读页暂时读不到书库"),
                                              QStringLiteral("书库数据库未打开，请检查书库位置后重启应用。"),
                                              m_bodyHost));
        m_bodyLayout->activate();
        viewport()->update();
        emit contentChanged();
        return;
    }

    QString continueError;
    QString listError;
    QString historyError;
    const QList<ContinueEntry> continueEntries = queryContinue(&continueError);
    const QList<ReadingListEntry> readingList = queryReadingList(&listError);
    const QList<HistoryItem> history = queryHistory(&historyError);

    ReadingDao reading(*m_database);
    const QDate today = QDate::currentDate();
    const QDate start = today.addDays(-(kChartDays - 1));
    const qint64 since14 = QDateTime(start, QTime(0, 0)).toSecsSinceEpoch();
    QString statError;
    const QList<DailyReadingStat> rawDaily = reading.durationByDayFor(since14, m_typeFilter, &statError);
    const qint64 totalSeconds = reading.totalDurationSecondsFor(0, m_typeFilter, &statError);
    const int sessionCount = reading.historyCountFor(0, m_typeFilter, &statError);

    QHash<QString, qint64> secondsByDay;
    for (const DailyReadingStat &stat : rawDaily)
        secondsByDay.insert(stat.day, stat.seconds);

    QList<DailyReadingStat> series;
    series.reserve(kChartDays);
    for (int i = 0; i < kChartDays; ++i) {
        const QDate day = start.addDays(i);
        DailyReadingStat stat;
        stat.day = day.toString(QStringLiteral("yyyy-MM-dd"));
        stat.seconds = secondsByDay.value(stat.day, 0);
        series.append(stat);
    }
    qint64 todaySeconds = 0;
    qint64 last7Seconds = 0;
    for (int i = 0; i < 7; ++i) {
        const qint64 secs = secondsByDay.value(today.addDays(-i).toString(QStringLiteral("yyyy-MM-dd")), 0);
        last7Seconds += secs;
        if (i == 0)
            todaySeconds = secs;
    }

    buildContinueSection(continueEntries, continueError);
    buildListsRow(readingList, listError, history, historyError);
    buildStatsSection(series, todaySeconds, last7Seconds, qMax<qint64>(0, totalSeconds),
                      qMax(0, sessionCount), statError);

    m_bodyLayout->activate();
    viewport()->update();
    emit contentChanged();
}

QWidget *ReadingPage::makeErrorCard(const QString &title, const QString &hint, QWidget *parent) const
{
    auto *card = new QFrame(parent);
    card->setObjectName(QStringLiteral("Card"));
    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(22, 18, 22, 18);
    lay->setSpacing(6);
    lay->addWidget(makeLabel(title, QStringLiteral("CardTitle"), card));
    auto *hintLabel = makeLabel(hint, QStringLiteral("SectionHint"), card);
    hintLabel->setWordWrap(true);
    lay->addWidget(hintLabel);
    return card;
}

void ReadingPage::buildContinueSection(const QList<ContinueEntry> &entries, const QString &error)
{
    auto *head = new QHBoxLayout;
    head->addWidget(makeLabel(QStringLiteral("继续阅读"), QStringLiteral("SectionTitle"), m_bodyHost));
    head->addSpacing(8);
    head->addWidget(makeLabel(QStringLiteral("按最近阅读时间排序 · 点击卡片直接开始阅读"),
                              QStringLiteral("SectionHint"), m_bodyHost));
    head->addStretch(1);
    m_bodyLayout->addLayout(head);

    if (!error.isEmpty()) {
        m_bodyLayout->addWidget(makeErrorCard(QStringLiteral("读取继续阅读失败"), error, m_bodyHost));
        return;
    }

    if (entries.isEmpty()) {
        auto *card = new QFrame(m_bodyHost);
        card->setObjectName(QStringLiteral("Card"));
        card->setMinimumHeight(92);
        auto *hl = new QHBoxLayout(card);
        hl->setContentsMargins(22, 16, 22, 16);
        hl->setSpacing(16);
        auto *col = new QVBoxLayout;
        col->setSpacing(6);
        col->addStretch(1);
        col->addWidget(makeLabel(QStringLiteral("还没有阅读进度"), QStringLiteral("CardTitle"), card));
        col->addWidget(makeLabel(QStringLiteral("从书架挑一本开始阅读，读过的书会按最近进度出现在这里。"),
                                 QStringLiteral("SectionHint"), card));
        col->addStretch(1);
        hl->addLayout(col, 1);
        auto *goShelfBtn = new QPushButton(QStringLiteral("去书架挑一本"), card);
        goShelfBtn->setObjectName(QStringLiteral("GhostBtn"));
        goShelfBtn->setCursor(Qt::PointingHandCursor);
        goShelfBtn->setFocusPolicy(Qt::NoFocus);
        goShelfBtn->setFixedHeight(32);
        connect(goShelfBtn, &QPushButton::clicked, this, &ReadingPage::shelfRequested);
        hl->addWidget(goShelfBtn, 0, Qt::AlignVCenter);
        m_bodyLayout->addWidget(card);
        return;
    }

    auto *gridHost = new QWidget(m_bodyHost);
    gridHost->setObjectName(QStringLiteral("PageCanvas"));
    auto *grid = new QGridLayout(gridHost);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(16);
    for (int c = 0; c < kContinueColumns; ++c)
        grid->setColumnStretch(c, 1);

    for (int i = 0; i < entries.size(); ++i) {
        const ContinueEntry &entry = entries.at(i);
        const Book &book = entry.summary.book;
        const ReadingProgress &progress = entry.progress;

        auto *card = new ClickableCard(book.id, gridHost);
        card->setObjectName(QStringLiteral("Card"));
        card->setFixedHeight(156);
        card->setToolTip(QStringLiteral("查看《%1》的简介").arg(book.title));
        auto *cl = new QHBoxLayout(card);
        cl->setContentsMargins(16, 16, 18, 16);
        cl->setSpacing(16);

        cl->addWidget(makeBookCover(book, card, QSize(92, 124)), 0, Qt::AlignVCenter);

        auto *info = new QVBoxLayout;
        info->setContentsMargins(0, 2, 0, 2);
        info->setSpacing(7);

        auto *badge = makeTypeBadge(book.type, card);
        makeMouseTransparent(badge);
        info->addWidget(badge, 0, Qt::AlignLeft);

        auto *title = new ElidedLabel(book.title, card);
        title->setObjectName(QStringLiteral("CardTitle"));
        title->setToolTip(book.title);
        makeMouseTransparent(title);
        info->addWidget(title);

        auto *meta = makeLabel(continueMeta(book, progress), QStringLiteral("CardMeta"), card);
        meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        makeMouseTransparent(meta);
        info->addWidget(meta);
        info->addStretch(1);

        auto *bar = new QProgressBar(card);
        bar->setObjectName(QStringLiteral("Progress"));
        bar->setRange(0, 100);
        bar->setValue(qBound(0, qRound(progress.finished ? 100.0 : progress.percent), 100));
        bar->setTextVisible(false);
        bar->setFixedHeight(5);
        bar->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        info->addWidget(bar);

        cl->addLayout(info, 1);
        connect(card, &ClickableCard::clicked, this, &ReadingPage::readRequested);
        grid->addWidget(card, i / kContinueColumns, i % kContinueColumns);
    }
    m_bodyLayout->addWidget(gridHost);
}

void ReadingPage::buildListsRow(const QList<ReadingListEntry> &list, const QString &listError,
                                const QList<HistoryItem> &history, const QString &historyError)
{
    auto *twoCol = new QHBoxLayout;
    twoCol->setSpacing(16);

    // ---------- 左：待读清单 ----------
    auto *wantCard = new QFrame(m_bodyHost);
    wantCard->setObjectName(QStringLiteral("Card"));
    auto *wantLay = new QVBoxLayout(wantCard);
    wantLay->setContentsMargins(20, 18, 20, 18);
    wantLay->setSpacing(10);

    auto *wantHead = new QHBoxLayout;
    wantHead->setSpacing(8);
    wantHead->addWidget(makeLabel(QStringLiteral("待读清单"), QStringLiteral("SectionTitle"), wantCard));
    wantHead->addWidget(makeLabel(QStringLiteral("共 %1 本").arg(list.size()), QStringLiteral("SectionHint"), wantCard));
    wantHead->addStretch(1);
    wantHead->addWidget(makeLabel(QStringLiteral("简介页或顶部「添加待读」可加入 · 点 × 移出"),
                                  QStringLiteral("SectionHint"), wantCard));
    wantLay->addLayout(wantHead);

    if (!listError.isEmpty()) {
        auto *err = makeLabel(QStringLiteral("读取待读清单失败：%1").arg(listError),
                              QStringLiteral("SectionHint"), wantCard);
        err->setWordWrap(true);
        wantLay->addWidget(err);
    } else if (list.isEmpty()) {
        wantLay->addStretch(1);
        auto *emptyTitle = makeLabel(QStringLiteral("待读清单是空的"), QStringLiteral("CardTitle"), wantCard);
        emptyTitle->setAlignment(Qt::AlignCenter);
        wantLay->addWidget(emptyTitle);
        auto *emptyHint = makeLabel(QStringLiteral("在简介页点「加入待读」，或用顶部「添加待读」从书库里挑一本。"),
                                    QStringLiteral("SectionHint"), wantCard);
        emptyHint->setAlignment(Qt::AlignCenter);
        emptyHint->setWordWrap(true);
        wantLay->addWidget(emptyHint);
        wantLay->addStretch(1);
    } else {
        const int shown = qMin(kMaxListRows, list.size());
        for (int i = 0; i < shown; ++i) {
            const ReadingListEntry &entry = list.at(i);
            auto *row = new ClickableCard(entry.book.id, wantCard);
            row->setObjectName(QStringLiteral("ReadingRow"));
            row->setFixedHeight(60);
            row->setToolTip(QStringLiteral("查看《%1》的简介").arg(entry.book.title));
            auto *rl = new QHBoxLayout(row);
            rl->setContentsMargins(8, 4, 6, 4);
            rl->setSpacing(10);
            rl->addWidget(makeBookCover(entry.book, row, QSize(36, 48)), 0, Qt::AlignVCenter);

            auto *col = new QVBoxLayout;
            col->setSpacing(3);
            col->addStretch(1);
            auto *title = new ElidedLabel(entry.book.title, row);
            title->setObjectName(QStringLiteral("RowTitle"));
            title->setToolTip(entry.book.title);
            makeMouseTransparent(title);
            col->addWidget(title);
            auto *meta = makeLabel(readingListMeta(entry.book.type, entry.hasProgress, entry.progress),
                                   QStringLiteral("RowMeta"), row);
            meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            makeMouseTransparent(meta);
            col->addWidget(meta);
            col->addStretch(1);
            rl->addLayout(col, 1);

            auto *badge = makeTypeBadge(entry.book.type, row);
            makeMouseTransparent(badge);
            rl->addWidget(badge, 0, Qt::AlignVCenter);

            auto *removeBtn = new QToolButton(row);
            removeBtn->setObjectName(QStringLiteral("ChipRemoveBtn"));
            removeBtn->setText(QStringLiteral("×"));
            removeBtn->setFixedSize(24, 24);
            removeBtn->setCursor(Qt::PointingHandCursor);
            removeBtn->setFocusPolicy(Qt::NoFocus);
            removeBtn->setToolTip(QStringLiteral("移出待读清单"));
            const qint64 bookId = entry.book.id;
            connect(removeBtn, &QToolButton::clicked, this, [this, bookId] {
                if (!m_database || !m_database->isOpen())
                    return;
                QString error;
                if (!ReadingDao(*m_database).removeFromReadingList(bookId, &error)) {
                    emit messageRequested(QStringLiteral("移出待读清单失败：%1").arg(error));
                    return;
                }
                reloadKeepingScroll();
                emit messageRequested(QStringLiteral("已移出待读清单"));
            });
            rl->addWidget(removeBtn, 0, Qt::AlignVCenter);

            connect(row, &ClickableCard::clicked, this, &ReadingPage::readRequested);
            wantLay->addWidget(row);
        }
        if (list.size() > shown) {
            wantLay->addWidget(makeLabel(QStringLiteral("还有 %1 本待读未显示").arg(list.size() - shown),
                                         QStringLiteral("SectionHint"), wantCard));
        }
        wantLay->addStretch(1);
    }
    twoCol->addWidget(wantCard, 1);

    // ---------- 右：阅读历史 ----------
    auto *histCard = new QFrame(m_bodyHost);
    histCard->setObjectName(QStringLiteral("Card"));
    auto *histLay = new QVBoxLayout(histCard);
    histLay->setContentsMargins(20, 18, 20, 18);
    histLay->setSpacing(8);

    auto *histHead = new QHBoxLayout;
    histHead->setSpacing(8);
    histHead->addWidget(makeLabel(QStringLiteral("阅读历史"), QStringLiteral("SectionTitle"), histCard));
    histHead->addWidget(makeLabel(Theme::privacyEnabled() ? QStringLiteral("已隐藏")
                                                           : QStringLiteral("最近 %1 条").arg(history.size()),
                                  QStringLiteral("SectionHint"), histCard));
    histHead->addStretch(1);
    histHead->addWidget(makeLabel(QStringLiteral("每次阅读一条时间轴记录"), QStringLiteral("SectionHint"), histCard));
    histLay->addLayout(histHead);

    if (Theme::privacyEnabled()) {
        histLay->addStretch(1);
        auto *privTitle = makeLabel(QStringLiteral("隐私模式已开启"), QStringLiteral("CardTitle"), histCard);
        privTitle->setAlignment(Qt::AlignCenter);
        histLay->addWidget(privTitle);
        auto *privHint = makeLabel(QStringLiteral("阅读历史已隐藏；关闭隐私模式后恢复显示。"),
                                   QStringLiteral("SectionHint"), histCard);
        privHint->setAlignment(Qt::AlignCenter);
        privHint->setWordWrap(true);
        histLay->addWidget(privHint);
        histLay->addStretch(1);
    } else if (!historyError.isEmpty()) {
        auto *err = makeLabel(QStringLiteral("读取阅读历史失败：%1").arg(historyError),
                              QStringLiteral("SectionHint"), histCard);
        err->setWordWrap(true);
        histLay->addWidget(err);
    } else if (history.isEmpty()) {
        histLay->addStretch(1);
        auto *emptyTitle = makeLabel(QStringLiteral("还没有阅读记录"), QStringLiteral("CardTitle"), histCard);
        emptyTitle->setAlignment(Qt::AlignCenter);
        histLay->addWidget(emptyTitle);
        auto *emptyHint = makeLabel(QStringLiteral("开始阅读后，每次阅读的时间、读到的位置和时长会出现在这里。"),
                                    QStringLiteral("SectionHint"), histCard);
        emptyHint->setAlignment(Qt::AlignCenter);
        emptyHint->setWordWrap(true);
        histLay->addWidget(emptyHint);
        histLay->addStretch(1);
    } else {
        const int shown = qMin(kMaxHistoryRows, history.size());
        for (int i = 0; i < shown; ++i) {
            const HistoryItem &item = history.at(i);
            const HistoryEntry &entry = item.entry;
            auto *row = new ClickableCard(entry.bookId, histCard);
            row->setObjectName(QStringLiteral("ReadingRow"));
            row->setFixedHeight(50);
            row->setToolTip(QStringLiteral("查看《%1》的简介").arg(item.bookTitle));
            auto *rl = new QHBoxLayout(row);
            rl->setContentsMargins(4, 4, 4, 4);
            rl->setSpacing(10);

            auto *dot = new QFrame(row);
            dot->setObjectName(QStringLiteral("TimelineDot"));
            dot->setFixedSize(7, 7);
            makeMouseTransparent(dot);
            rl->addWidget(dot, 0, Qt::AlignVCenter);

            auto *timeLabel = makeLabel(formatHistoryTime(entry.startedAt), QStringLiteral("RowMeta"), row);
            timeLabel->setFixedWidth(92);
            timeLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            makeMouseTransparent(timeLabel);
            rl->addWidget(timeLabel, 0, Qt::AlignVCenter);

            auto *col = new QVBoxLayout;
            col->setSpacing(3);
            col->addStretch(1);
            auto *title = new ElidedLabel(item.bookTitle, row);
            title->setObjectName(QStringLiteral("RowTitle"));
            title->setToolTip(item.bookTitle);
            makeMouseTransparent(title);
            col->addWidget(title);

            QStringList parts;
            if (!entry.detail.isEmpty())
                parts << entry.detail;
            const int pct = qBound(0, qRound(entry.percent), 100);
            if (pct > 0)
                parts << QStringLiteral("已读 %1%").arg(pct);
            if (entry.durationSeconds > 0)
                parts << QStringLiteral("阅读 %1").arg(formatDurationShort(entry.durationSeconds));
            auto *meta = makeLabel(parts.isEmpty() ? QStringLiteral("—") : parts.join(QStringLiteral(" · ")),
                                   QStringLiteral("RowMeta"), row);
            meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            makeMouseTransparent(meta);
            col->addWidget(meta);
            col->addStretch(1);
            rl->addLayout(col, 1);

            auto *badge = makeTypeBadge(item.bookType, row);
            makeMouseTransparent(badge);
            rl->addWidget(badge, 0, Qt::AlignVCenter);

            connect(row, &ClickableCard::clicked, this, &ReadingPage::readRequested);
            histLay->addWidget(row);
        }
        if (history.size() > shown) {
            histLay->addWidget(makeLabel(QStringLiteral("仅显示最近 %1 条 · 共 %2 条").arg(shown).arg(history.size()),
                                         QStringLiteral("SectionHint"), histCard));
        }
        histLay->addStretch(1);
    }
    twoCol->addWidget(histCard, 1);
    m_bodyLayout->addLayout(twoCol);
}

void ReadingPage::buildStatsSection(const QList<DailyReadingStat> &daily, qint64 todaySeconds,
                                    qint64 last7Seconds, qint64 totalSeconds, int sessionCount,
                                    const QString &error)
{
    auto *statCard = new QFrame(m_bodyHost);
    statCard->setObjectName(QStringLiteral("Card"));
    auto *statLay = new QVBoxLayout(statCard);
    statLay->setContentsMargins(20, 18, 20, 18);
    statLay->setSpacing(12);

    const QString scopeText = m_typeFilter.has_value() ? typeText(*m_typeFilter) : QStringLiteral("全部");
    auto *head = new QHBoxLayout;
    head->addWidget(makeLabel(QStringLiteral("阅读统计"), QStringLiteral("SectionTitle"), statCard));
    head->addSpacing(8);
    head->addWidget(makeLabel(QStringLiteral("最近 14 天 · %1").arg(scopeText),
                              QStringLiteral("SectionHint"), statCard));
    head->addStretch(1);
    statLay->addLayout(head);

    if (!error.isEmpty()) {
        auto *err = makeLabel(QStringLiteral("读取阅读统计失败：%1").arg(error),
                              QStringLiteral("SectionHint"), statCard);
        err->setWordWrap(true);
        statLay->addWidget(err);
        m_bodyLayout->addWidget(statCard);
        return;
    }

    // ---------- 四个统计数字 ----------
    auto *tiles = new QHBoxLayout;
    tiles->setSpacing(10);
    struct TileDef { QString caption; QString value; };
    const QList<TileDef> tileDefs = {
        { QStringLiteral("今日阅读"), formatDurationShort(todaySeconds) },
        { QStringLiteral("近 7 天"), formatDurationShort(last7Seconds) },
        { QStringLiteral("累计阅读"), formatDurationShort(totalSeconds) },
        { QStringLiteral("阅读次数"), QStringLiteral("%1 次").arg(sessionCount) },
    };
    for (const TileDef &def : tileDefs) {
        auto *tile = new QFrame(statCard);
        tile->setObjectName(QStringLiteral("StatTile"));
        auto *tl = new QVBoxLayout(tile);
        tl->setContentsMargins(14, 10, 14, 10);
        tl->setSpacing(4);
        tl->addWidget(makeLabel(def.value, QStringLiteral("StatTileValue"), tile));
        tl->addWidget(makeLabel(def.caption, QStringLiteral("StatTileLabel"), tile));
        tiles->addWidget(tile, 1);
    }
    statLay->addLayout(tiles);

    // ---------- 近 14 天柱状图 ----------
    qint64 maxSeconds = 0;
    for (const DailyReadingStat &stat : daily)
        maxSeconds = qMax(maxSeconds, stat.seconds);

    const QString todayKey = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    auto *chartHost = new QWidget(statCard);
    auto *chartLay = new QHBoxLayout(chartHost);
    chartLay->setContentsMargins(0, 4, 0, 0);
    chartLay->setSpacing(6);
    for (const DailyReadingStat &stat : daily) {
        auto *colWidget = new QWidget(chartHost);
        colWidget->setFixedHeight(80);
        auto *col = new QVBoxLayout(colWidget);
        col->setContentsMargins(0, 0, 0, 0);
        col->setSpacing(4);
        col->addStretch(1);

        const bool isToday = (stat.day == todayKey);
        const bool hasData = stat.seconds > 0;
        int height = 4;
        if (hasData && maxSeconds > 0)
            height = qBound(6, int(qRound(stat.seconds * 54.0 / double(maxSeconds))), 54);
        auto *bar = new QFrame(colWidget);
        bar->setObjectName((isToday && hasData) ? QStringLiteral("StatBarAccent")
                                                : (hasData ? QStringLiteral("StatBar") : QStringLiteral("StatBarMuted")));
        bar->setFixedSize(20, height);
        bar->setToolTip(QStringLiteral("%1 · %2").arg(stat.day, formatDurationShort(stat.seconds)));
        col->addWidget(bar, 0, Qt::AlignHCenter);

        const QDate date = QDate::fromString(stat.day, QStringLiteral("yyyy-MM-dd"));
        auto *dayLabel = makeLabel(date.toString(QStringLiteral("M/d")), QStringLiteral("ChartDay"), colWidget);
        dayLabel->setAlignment(Qt::AlignCenter);
        col->addWidget(dayLabel);
        chartLay->addWidget(colWidget, 1);
    }
    statLay->addWidget(chartHost);

    if (sessionCount <= 0) {
        statLay->addWidget(makeLabel(QStringLiteral("还没有阅读记录；开始阅读后这里会自动累计时长并按天显示。"),
                                     QStringLiteral("SectionHint"), statCard));
    }
    m_bodyLayout->addWidget(statCard);
}

#include "ReadingPage.moc"
