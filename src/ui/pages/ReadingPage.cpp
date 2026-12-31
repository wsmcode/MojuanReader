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
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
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
constexpr int kMaxContinueCards = 6;
constexpr int kMaxListRows = 6;
constexpr int kMaxHistoryRows = 6;
constexpr int kChartDays = 14;   // 只用来算「今日 / 近 7 天」时长，不再画柱状图

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(objectName);
    return label;
}

/** 书卷气的标题字体：优先思源宋体 / 宋体，跟封面占位字的字体族一致 */
QFont serifFont(int pixelSize, QFont::Weight weight = QFont::DemiBold)
{
    QFont font;
    font.setFamilies({QStringLiteral("Source Han Serif SC"), QStringLiteral("Noto Serif SC"),
                      QStringLiteral("SimSun"), QStringLiteral("Microsoft YaHei UI")});
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    return font;
}

QLabel *makeSerifLabel(const QString &text, int pixelSize, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setFont(serifFont(pixelSize));
    label->setStyleSheet(QStringLiteral("color: #1c1a15; background: transparent;"));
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

QFrame *makeHairline(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background: #e1dcd0; border: none;"));
    line->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    return line;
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

int progressPercent(const ReadingProgress &p)
{
    return qBound(0, qRound(p.finished ? 100.0 : p.percent), 100);
}

QString continueMeta(const Book &book, const ReadingProgress &p)
{
    const int pct = progressPercent(p);
    if (p.finished)
        return QStringLiteral("已读完");
    if (book.type == BookType::Novel) {
        if (p.chapterIndex > 0)
            return QStringLiteral("第 %1 章 · 已读 %2%").arg(p.chapterIndex + 1).arg(pct);
        return QStringLiteral("已读 %1%").arg(pct);
    }
    if (p.pageCount > 0) {
        const int current = qBound(1, p.pageIndex + 1, p.pageCount);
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
        const int pct = progressPercent(progress);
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

/** 单行文字：宽不够时中间省略（time / meta 用） */
class ElidedMetaLabel : public QLabel
{
public:
    explicit ElidedMetaLabel(const QString &text, QWidget *parent = nullptr)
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
    root->setSpacing(22);

    // ---------- 页头：标题 + 副标题 + 类型筛选 ----------
    auto *header = new QHBoxLayout;
    header->setSpacing(12);

    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(QStringLiteral("阅读"), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(QStringLiteral("接着上次读到的地方继续"),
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

    // 主体内容在 reload() 时整体重建
    m_bodyHost = new QWidget(canvas);
    m_bodyHost->setObjectName(QStringLiteral("PageCanvas"));
    m_bodyLayout = new QVBoxLayout(m_bodyHost);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(22);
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

    // 统计只留一行页脚：今日 / 近 7 天 / 累计 / 次数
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
    qint64 todaySeconds = 0;
    qint64 last7Seconds = 0;
    for (int i = 0; i < 7; ++i) {
        const qint64 secs = secondsByDay.value(today.addDays(-i).toString(QStringLiteral("yyyy-MM-dd")), 0);
        last7Seconds += secs;
        if (i == 0)
            todaySeconds = secs;
    }

    // 1) 主位「继续阅读」：只有最近在读的一本
    buildHero(continueEntries, continueError);

    // 2) 其余在读：横向封面条（已读完的归书架，不算“在读”）
    QList<ContinueEntry> inProgress;
    for (int i = 1; i < continueEntries.size(); ++i) {
        if (!continueEntries.at(i).progress.finished)
            inProgress.append(continueEntries.at(i));
    }
    if (!inProgress.isEmpty())
        buildInProgress(inProgress);

    // 3) 待读清单 + 阅读记录（两列，不带卡片边框）
    buildListsRow(readingList, listError, history, historyError);

    // 4) 页脚一行统计
    buildStatsFooter(todaySeconds, last7Seconds, qMax<qint64>(0, totalSeconds),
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

void ReadingPage::buildHeroEmpty()
{
    auto *card = new QFrame(m_bodyHost);
    card->setObjectName(QStringLiteral("Card"));
    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(24, 54, 24, 54);
    lay->setSpacing(12);

    auto *title = makeSerifLabel(QStringLiteral("还没有在读的书"), 24, card);
    title->setAlignment(Qt::AlignCenter);
    lay->addWidget(title);

    auto *hint = makeLabel(QStringLiteral("从书架挑一本开始，读过的书会按最近进度出现在这里。"),
                           QStringLiteral("SectionHint"), card);
    hint->setAlignment(Qt::AlignCenter);
    lay->addWidget(hint);

    lay->addSpacing(6);

    auto *goShelfBtn = new QPushButton(QStringLiteral("去书架挑一本"), card);
    goShelfBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    goShelfBtn->setCursor(Qt::PointingHandCursor);
    goShelfBtn->setFocusPolicy(Qt::NoFocus);
    goShelfBtn->setFixedHeight(36);
    goShelfBtn->setMinimumWidth(132);
    connect(goShelfBtn, &QPushButton::clicked, this, &ReadingPage::shelfRequested);
    lay->addWidget(goShelfBtn, 0, Qt::AlignHCenter);
}

void ReadingPage::buildHero(const QList<ContinueEntry> &entries, const QString &error)
{
    if (!error.isEmpty()) {
        m_bodyLayout->addWidget(makeErrorCard(QStringLiteral("读取阅读进度失败"), error, m_bodyHost));
        return;
    }
    if (entries.isEmpty()) {
        buildHeroEmpty();
        return;
    }

    const ContinueEntry &entry = entries.first();
    const Book &book = entry.summary.book;
    const ReadingProgress &progress = entry.progress;

    auto *card = new QFrame(m_bodyHost);
    card->setObjectName(QStringLiteral("Card"));
    auto *lay = new QHBoxLayout(card);
    lay->setContentsMargins(26, 24, 28, 24);
    lay->setSpacing(28);

    // 左：大封面（点击看简介）
    auto *coverHit = new ClickableCard(book.id, card);
    coverHit->setFixedSize(180, 240);
    coverHit->setToolTip(QStringLiteral("查看《%1》的简介").arg(book.title));
    auto *coverLay = new QVBoxLayout(coverHit);
    coverLay->setContentsMargins(0, 0, 0, 0);
    coverLay->addWidget(makeBookCover(book, coverHit, QSize(180, 240)));
    connect(coverHit, &ClickableCard::clicked, this, &ReadingPage::bookOpenRequested);
    lay->addWidget(coverHit, 0, Qt::AlignVCenter);

    // 右：文字信息，限制最大宽度，避免超宽窗口里被拉散
    auto *info = new QWidget(card);
    info->setMaximumWidth(560);
    auto *infoLay = new QVBoxLayout(info);
    infoLay->setContentsMargins(0, 6, 0, 6);
    infoLay->setSpacing(10);

    // 顶行：类型角标 + 作者 ......... 上次阅读时间
    auto *metaRow = new QHBoxLayout;
    metaRow->setSpacing(10);
    metaRow->addWidget(makeTypeBadge(book.type, info), 0, Qt::AlignVCenter);
    const QString authorText = book.author.isEmpty() ? QStringLiteral("暂无作者信息") : book.author;
    metaRow->addWidget(makeLabel(authorText, QStringLiteral("SectionHint"), info), 0, Qt::AlignVCenter);
    metaRow->addStretch(1);
    if (entry.summary.lastReadAt > 0) {
        metaRow->addWidget(makeLabel(QStringLiteral("上次阅读 %1").arg(formatHistoryTime(entry.summary.lastReadAt)),
                                     QStringLiteral("SectionHint"), info), 0, Qt::AlignVCenter);
    }
    infoLay->addLayout(metaRow);

    // 书名：宋体大字
    auto *title = new ElidedLabel(book.title, info);
    title->setFont(serifFont(30));
    title->setStyleSheet(QStringLiteral("color: #1c1a15; background: transparent;"));
    title->setToolTip(book.title);
    title->setMinimumHeight(44);
    infoLay->addWidget(title);

    // 进度文字 + 细进度条
    infoLay->addWidget(makeLabel(continueMeta(book, progress), QStringLiteral("SectionHint"), info));

    auto *bar = new QProgressBar(info);
    bar->setObjectName(QStringLiteral("Progress"));
    bar->setRange(0, 100);
    bar->setValue(progressPercent(progress));
    bar->setTextVisible(false);
    bar->setFixedSize(360, 5);
    infoLay->addWidget(bar, 0, Qt::AlignLeft);

    infoLay->addStretch(1);

    // 操作：继续阅读（主按钮）+ 查看简介（次按钮）
    auto *actions = new QHBoxLayout;
    actions->setSpacing(10);
    auto *readBtn = new QPushButton(progress.finished ? QStringLiteral("重新阅读")
                                                      : QStringLiteral("继续阅读"), info);
    readBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    readBtn->setCursor(Qt::PointingHandCursor);
    readBtn->setFocusPolicy(Qt::NoFocus);
    readBtn->setFixedHeight(38);
    readBtn->setMinimumWidth(124);
    const qint64 bookId = book.id;
    connect(readBtn, &QPushButton::clicked, this, [this, bookId] { emit readRequested(bookId); });
    actions->addWidget(readBtn);

    auto *detailBtn = new QPushButton(QStringLiteral("查看简介"), info);
    detailBtn->setObjectName(QStringLiteral("GhostBtn"));
    detailBtn->setCursor(Qt::PointingHandCursor);
    detailBtn->setFocusPolicy(Qt::NoFocus);
    detailBtn->setFixedHeight(38);
    detailBtn->setMinimumWidth(96);
    connect(detailBtn, &QPushButton::clicked, this, [this, bookId] { emit bookOpenRequested(bookId); });
    actions->addWidget(detailBtn);
    actions->addStretch(1);
    infoLay->addLayout(actions);

    lay->addWidget(info, 0, Qt::AlignVCenter);
    lay->addStretch(1);

    m_bodyLayout->addWidget(card);
}

void ReadingPage::buildInProgress(const QList<ContinueEntry> &rest)
{
    if (rest.isEmpty())
        return;

    auto *head = new QHBoxLayout;
    head->setSpacing(8);
    head->addWidget(makeLabel(QStringLiteral("在读"), QStringLiteral("SectionTitle"), m_bodyHost));
    head->addWidget(makeLabel(QStringLiteral("其他读到一半的书 · 点击封面接着读"),
                              QStringLiteral("SectionHint"), m_bodyHost));
    head->addStretch(1);
    m_bodyLayout->addLayout(head);

    auto *rowHost = new QWidget(m_bodyHost);
    rowHost->setObjectName(QStringLiteral("PageCanvas"));
    auto *row = new QHBoxLayout(rowHost);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);

    for (const ContinueEntry &entry : rest) {
        const Book &book = entry.summary.book;
        auto *tile = new ClickableCard(book.id, rowHost);
        tile->setFixedWidth(102);
        tile->setToolTip(QStringLiteral("继续阅读《%1》").arg(book.title));
        auto *tl = new QVBoxLayout(tile);
        tl->setContentsMargins(1, 1, 1, 6);
        tl->setSpacing(6);
        tl->addWidget(makeBookCover(book, tile, QSize(100, 134)), 0, Qt::AlignHCenter);

        auto *title = new ElidedLabel(book.title, tile);
        title->setObjectName(QStringLiteral("RowTitle"));
        title->setToolTip(book.title);
        title->setFixedWidth(100);
        makeMouseTransparent(title);
        tl->addWidget(title);

        const int pct = progressPercent(entry.progress);
        const QString metaText = entry.progress.finished ? QStringLiteral("已读完")
                                                         : QStringLiteral("已读 %1%").arg(pct);
        auto *meta = new ElidedMetaLabel(metaText, tile);
        meta->setObjectName(QStringLiteral("RowMeta"));
        meta->setFixedWidth(100);
        makeMouseTransparent(meta);
        tl->addWidget(meta);

        connect(tile, &ClickableCard::clicked, this, &ReadingPage::readRequested);
        row->addWidget(tile, 0, Qt::AlignTop);
    }
    row->addStretch(1);
    m_bodyLayout->addWidget(rowHost);
}

void ReadingPage::buildListsRow(const QList<ReadingListEntry> &list, const QString &listError,
                                const QList<HistoryItem> &history, const QString &historyError)
{
    auto *twoCol = new QHBoxLayout;
    twoCol->setSpacing(44);
    twoCol->setAlignment(Qt::AlignTop);

    // ---------- 左：待读清单（开放列表，不套卡片） ----------
    auto *wantCol = new QVBoxLayout;
    wantCol->setContentsMargins(0, 0, 0, 0);
    wantCol->setSpacing(4);

    auto *wantHead = new QHBoxLayout;
    wantHead->setSpacing(8);
    wantHead->addWidget(makeLabel(QStringLiteral("待读清单"), QStringLiteral("SectionTitle"), m_bodyHost));
    wantHead->addWidget(makeLabel(QStringLiteral("共 %1 本").arg(list.size()),
                                  QStringLiteral("SectionHint"), m_bodyHost));
    wantHead->addStretch(1);
    wantHead->addWidget(makeLabel(QStringLiteral("简介页或顶部「添加待读」可加入"),
                                  QStringLiteral("SectionHint"), m_bodyHost));
    wantCol->addLayout(wantHead);
    wantCol->addSpacing(4);
    auto *wantLine = makeHairline(m_bodyHost);
    wantCol->addWidget(wantLine);
    wantCol->addSpacing(2);

    if (!listError.isEmpty()) {
        auto *err = makeLabel(QStringLiteral("读取待读清单失败：%1").arg(listError),
                              QStringLiteral("SectionHint"), m_bodyHost);
        err->setWordWrap(true);
        wantCol->addWidget(err);
    } else if (list.isEmpty()) {
        auto *empty = makeLabel(QStringLiteral("待读清单是空的 —— 在简介页点「加入待读」，或用顶部「添加待读」从书架上挑一本。"),
                                QStringLiteral("SectionHint"), m_bodyHost);
        empty->setWordWrap(true);
        empty->setContentsMargins(2, 12, 0, 12);
        wantCol->addWidget(empty);
    } else {
        const int shown = qMin(kMaxListRows, list.size());
        for (int i = 0; i < shown; ++i) {
            const ReadingListEntry &entry = list.at(i);
            auto *row = new ClickableCard(entry.book.id, m_bodyHost);
            row->setObjectName(QStringLiteral("ReadingRow"));
            row->setFixedHeight(56);
            row->setToolTip(QStringLiteral("开始阅读《%1》").arg(entry.book.title));
            auto *rl = new QHBoxLayout(row);
            rl->setContentsMargins(6, 4, 6, 4);
            rl->setSpacing(12);
            rl->addWidget(makeBookCover(entry.book, row, QSize(34, 44)), 0, Qt::AlignVCenter);

            auto *col = new QVBoxLayout;
            col->setSpacing(2);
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
            wantCol->addWidget(row);
        }
        if (list.size() > shown) {
            auto *more = makeLabel(QStringLiteral("还有 %1 本待读未显示").arg(list.size() - shown),
                                   QStringLiteral("SectionHint"), m_bodyHost);
            more->setContentsMargins(2, 6, 0, 0);
            wantCol->addWidget(more);
        }
    }
    wantCol->addStretch(1);
    twoCol->addLayout(wantCol, 1);

    // ---------- 右：阅读记录（同样的开放列表） ----------
    auto *histCol = new QVBoxLayout;
    histCol->setContentsMargins(0, 0, 0, 0);
    histCol->setSpacing(4);

    auto *histHead = new QHBoxLayout;
    histHead->setSpacing(8);
    histHead->addWidget(makeLabel(QStringLiteral("阅读记录"), QStringLiteral("SectionTitle"), m_bodyHost));
    histHead->addWidget(makeLabel(QStringLiteral("最近 %1 条").arg(history.size()),
                                  QStringLiteral("SectionHint"), m_bodyHost));
    histHead->addStretch(1);
    histCol->addLayout(histHead);
    histCol->addSpacing(4);
    histCol->addWidget(makeHairline(m_bodyHost));
    histCol->addSpacing(2);

    if (!historyError.isEmpty()) {
        auto *err = makeLabel(QStringLiteral("读取阅读记录失败：%1").arg(historyError),
                              QStringLiteral("SectionHint"), m_bodyHost);
        err->setWordWrap(true);
        histCol->addWidget(err);
    } else if (history.isEmpty()) {
        auto *empty = makeLabel(QStringLiteral("还没有阅读记录 —— 读过的书会在这里留下时间和进度。"),
                                QStringLiteral("SectionHint"), m_bodyHost);
        empty->setWordWrap(true);
        empty->setContentsMargins(2, 12, 0, 12);
        histCol->addWidget(empty);
    } else {
        const int shown = qMin(kMaxHistoryRows, history.size());
        for (int i = 0; i < shown; ++i) {
            const HistoryItem &item = history.at(i);
            const HistoryEntry &entry = item.entry;
            auto *row = new ClickableCard(entry.bookId, m_bodyHost);
            row->setObjectName(QStringLiteral("ReadingRow"));
            row->setFixedHeight(46);
            row->setToolTip(QStringLiteral("继续阅读《%1》").arg(item.bookTitle));
            auto *rl = new QHBoxLayout(row);
            rl->setContentsMargins(6, 4, 6, 4);
            rl->setSpacing(12);

            auto *timeLabel = makeLabel(formatHistoryTime(entry.startedAt), QStringLiteral("RowMeta"), row);
            timeLabel->setFixedWidth(96);
            timeLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            makeMouseTransparent(timeLabel);
            rl->addWidget(timeLabel, 0, Qt::AlignVCenter);

            auto *col = new QVBoxLayout;
            col->setSpacing(2);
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
                parts << QStringLiteral("读了 %1").arg(formatDurationShort(entry.durationSeconds));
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
            histCol->addWidget(row);
        }
        if (history.size() > shown) {
            auto *more = makeLabel(QStringLiteral("仅显示最近 %1 条 · 共 %2 条").arg(shown).arg(history.size()),
                                   QStringLiteral("SectionHint"), m_bodyHost);
            more->setContentsMargins(2, 6, 0, 0);
            histCol->addWidget(more);
        }
    }
    histCol->addStretch(1);
    twoCol->addLayout(histCol, 1);

    m_bodyLayout->addLayout(twoCol);
}

void ReadingPage::buildStatsFooter(qint64 todaySeconds, qint64 last7Seconds, qint64 totalSeconds,
                                   int sessionCount, const QString &error)
{
    if (!error.isEmpty())
        return;   // 统计只做页脚点缀，读不到就不显示，不打断主内容

    QString text;
    if (sessionCount <= 0) {
        text = QStringLiteral("开始阅读后，这里会记下你的阅读时长。");
    } else {
        text = QStringLiteral("今日 %1 · 近 7 天 %2 · 累计 %3 · 共 %4 次阅读")
                   .arg(formatDurationShort(todaySeconds),
                        formatDurationShort(last7Seconds),
                        formatDurationShort(totalSeconds))
                   .arg(sessionCount);
    }
    auto *wrap = new QWidget(m_bodyHost);
    auto *wl = new QVBoxLayout(wrap);
    wl->setContentsMargins(0, 6, 0, 0);
    wl->setSpacing(10);
    wl->addWidget(makeHairline(wrap));
    auto *label = makeLabel(text, QStringLiteral("SectionHint"), wrap);
    wl->addWidget(label);
    m_bodyLayout->addWidget(wrap);
}

#include "ReadingPage.moc"
