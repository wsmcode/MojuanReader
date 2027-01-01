#include "ReadingPage.h"

#include "../CoverCache.h"
#include "../CoverPlaceholder.h"
#include "../ReadingStatsWidgets.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include "data/BookDao.h"
#include "data/Database.h"
#include "data/ReadingDao.h"

#include <QApplication>
#include <QBoxLayout>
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
#include <QPainterPath>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSize>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include "../L10n.h"

namespace {

// 顶部留白：标题栏 + 工具栏的高度，再空 20px，让第一屏内容正好落在工具栏下面
constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kContinueColumns = 3;
constexpr int kMaxContinueCards = 6;
constexpr int kMaxListRows = 6;
constexpr int kMaxHistoryRows = 6;
constexpr int kChartDays = 14;
constexpr int kHeatmapWeeks = 53;
constexpr int kMonthTopBooks = 4;

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(objectName);
    return label;
}

QString typeText(BookType type)
{
    return type == BookType::Novel ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"));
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
        return L10n::ui(QStringLiteral("0 分钟"));
    if (seconds < 60)
        return L10n::ui(QStringLiteral("%1 秒")).arg(seconds);
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return L10n::ui(QStringLiteral("%1 分钟")).arg(minutes);
    const qint64 hours = minutes / 60;
    const qint64 rest = minutes % 60;
    return rest > 0 ? L10n::ui(QStringLiteral("%1 小时 %2 分")).arg(hours).arg(rest)
                    : L10n::ui(QStringLiteral("%1 小时")).arg(hours);
}

QString formatHistoryTime(qint64 secs)
{
    if (secs <= 0)
        return QStringLiteral("—");
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(secs);
    const QDate date = dt.date();
    const QDate today = QDate::currentDate();
    if (date == today)
        return L10n::ui(QStringLiteral("今天 %1")).arg(dt.toString(QStringLiteral("HH:mm")));
    if (date == today.addDays(-1))
        return L10n::ui(QStringLiteral("昨天 %1")).arg(dt.toString(QStringLiteral("HH:mm")));
    if (date.year() == today.year())
        return dt.toString(L10n::ui(QStringLiteral("M 月 d 日 HH:mm")));
    return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString monthTitleText(const QDate &month)
{
    return L10n::ui(QStringLiteral("%1 年 %2 月")).arg(month.year()).arg(month.month());
}

QString continueMeta(const Book &book, const ReadingProgress &p)
{
    const int pct = qBound(0, qRound(p.percent), 100);
    if (p.finished)
        return L10n::ui(QStringLiteral("已读完 · 100%"));
    if (book.type == BookType::Novel) {
        if (p.chapterIndex > 0)
            return L10n::ui(QStringLiteral("第 %1 章 · 已读 %2%")).arg(p.chapterIndex + 1).arg(pct);
        return L10n::ui(QStringLiteral("已读 %1%")).arg(pct);
    }
    if (p.pageCount > 0) {
        const int current = qBound(1, p.pageIndex + 1, p.pageCount);
        if (p.chapterIndex > 0)
            return L10n::ui(QStringLiteral("第 %1 集 · 第 %2 / %3 页 · 已读 %4%"))
                    .arg(p.chapterIndex + 1).arg(current).arg(p.pageCount).arg(pct);
        return L10n::ui(QStringLiteral("第 %1 / %2 页 · 已读 %3%")).arg(current).arg(p.pageCount).arg(pct);
    }
    return L10n::ui(QStringLiteral("已读 %1%")).arg(pct);
}

QString readingListMeta(BookType type, bool hasProgress, const ReadingProgress &progress)
{
    QString state;
    if (!hasProgress) {
        state = L10n::ui(QStringLiteral("未开始"));
    } else if (progress.finished) {
        state = L10n::ui(QStringLiteral("已读完"));
    } else {
        const int pct = qBound(0, qRound(progress.percent), 100);
        const bool started = pct > 0 || progress.pageIndex > 0 || progress.chapterIndex > 0;
        state = started ? L10n::ui(QStringLiteral("已读 %1%")).arg(pct) : L10n::ui(QStringLiteral("未开始"));
    }
    return QStringLiteral("%1 · %2").arg(typeText(type), state);
}

CoverPlaceholder *makeBookCover(const Book &book, QWidget *parent, const QSize &size)
{
    auto *cover = new CoverPlaceholder(book.title, parent);
    cover->setFixedSize(size);
    if (!book.coverPath.isEmpty()) {
        const QPixmap pixmap = CoverCache::load(book.coverPath);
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

/** 待读行左侧的拖动柄：两列三排小点，纯装饰，不拦截鼠标点击 */
class DragGrip : public QWidget
{
public:
    explicit DragGrip(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(10, 24);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        QColor c = Theme::muted();
        c.setAlpha(Theme::isDarkMode() ? 185 : 150);
        p.setBrush(c);
        const int cx[2] = { 2, 7 };
        const int cy[3] = { 7, 12, 17 };
        for (int r = 0; r < 3; ++r) {
            for (int col = 0; col < 2; ++col)
                p.drawEllipse(QPointF(cx[col], cy[r]), 1.35, 1.35);
        }
    }
};

class ReorderableRows;

/** 待读清单里可按住拖动的行：轻点打开阅读，拖动超过阈值进入排序 */
class DragRow : public QFrame
{
    Q_OBJECT
public:
    explicit DragRow(qint64 bookId, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_bookId(bookId)
    {
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::PointingHandCursor);
    }

    qint64 bookId() const { return m_bookId; }
    void setReorderList(ReorderableRows *list) { m_list = list; }
    void setDragging(bool on)
    {
        m_draggingVisual = on;
        update();
    }

signals:
    void clicked(qint64 bookId);

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    qint64 m_bookId = 0;
    ReorderableRows *m_list = nullptr;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_dragging = false;
    bool m_draggingVisual = false;
    QPoint m_pressGlobal;
};

/** 待读清单容器：拖动时按鼠标位置实时交换行，松手后把新顺序交给页面保存 */
class ReorderableRows : public QWidget
{
    Q_OBJECT
public:
    explicit ReorderableRows(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(0, 0, 0, 0);
        m_layout->setSpacing(6);
        setAttribute(Qt::WA_StyledBackground, false);
    }

    void addRow(DragRow *row)
    {
        row->setReorderList(this);
        m_rows.append(row);
        m_layout->addWidget(row);
    }

    void beginDrag(DragRow *row, const QPoint &globalPos);
    void dragMove(DragRow *row, const QPoint &globalPos);
    void endDrag(DragRow *row);

signals:
    void orderChanged(const QList<qint64> &bookIds);

private:
    void reorderTo(const QPoint &globalPos);
    void autoScroll();

    QVBoxLayout *m_layout = nullptr;
    QList<DragRow *> m_rows;
    DragRow *m_dragRow = nullptr;
    QList<qint64> m_startIds;
    QPoint m_lastGlobalPos;
    QTimer *m_scrollTimer = nullptr;
};

void DragRow::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    update();
    QFrame::enterEvent(event);
}

void DragRow::leaveEvent(QEvent *event)
{
    m_hovered = false;
    update();
    QFrame::leaveEvent(event);
}

void DragRow::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event);
    if (!m_hovered && !m_draggingVisual)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_draggingVisual) {
        p.setPen(QPen(Theme::accent(), 1.3));
        p.setBrush(Theme::mix(Theme::card(), Theme::accentSoft(), 0.55));
        p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 7, 7);
    } else {
        p.setPen(Qt::NoPen);
        QColor wash = Theme::accent();
        wash.setAlpha(Theme::isDarkMode() ? 28 : 16);
        p.setBrush(wash);
        p.drawRoundedRect(rect(), 7, 7);
    }
}

void DragRow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_dragging = false;
        m_pressGlobal = event->globalPosition().toPoint();
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void DragRow::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_pressed || !m_list)
        return;
    const QPoint gp = event->globalPosition().toPoint();
    if (!m_dragging) {
        if ((gp - m_pressGlobal).manhattanLength() < QApplication::startDragDistance())
            return;
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
        setDragging(true);
        grabMouse();
        m_list->beginDrag(this, gp);
    }
    m_list->dragMove(this, gp);
    event->accept();
}

void DragRow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QFrame::mouseReleaseEvent(event);
        return;
    }
    if (m_dragging) {
        if (m_list) {
            m_list->dragMove(this, event->globalPosition().toPoint());
            m_list->endDrag(this);
        }
        releaseMouse();
        m_dragging = false;
        m_pressed = false;
        setDragging(false);
        setCursor(Qt::PointingHandCursor);
        event->accept();
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed = false;
    if (wasPressed && rect().contains(event->position().toPoint()))
        emit clicked(m_bookId);
    event->accept();
}

void ReorderableRows::beginDrag(DragRow *row, const QPoint &globalPos)
{
    m_dragRow = row;
    m_lastGlobalPos = globalPos;
    m_startIds.clear();
    for (DragRow *r : m_rows)
        m_startIds.append(r->bookId());
    row->raise();
    if (!m_scrollTimer) {
        m_scrollTimer = new QTimer(this);
        m_scrollTimer->setInterval(30);
        connect(m_scrollTimer, &QTimer::timeout, this, &ReorderableRows::autoScroll);
    }
    m_scrollTimer->start();
}

void ReorderableRows::dragMove(DragRow *row, const QPoint &globalPos)
{
    if (!m_dragRow || row != m_dragRow)
        return;
    m_lastGlobalPos = globalPos;
    reorderTo(globalPos);
}

void ReorderableRows::endDrag(DragRow *row)
{
    if (!m_dragRow || row != m_dragRow)
        return;
    if (m_scrollTimer)
        m_scrollTimer->stop();
    m_dragRow = nullptr;
    QList<qint64> ids;
    ids.reserve(m_rows.size());
    for (DragRow *r : m_rows)
        ids.append(r->bookId());
    if (ids != m_startIds)
        emit orderChanged(ids);
    m_startIds.clear();
}

void ReorderableRows::reorderTo(const QPoint &globalPos)
{
    if (!m_dragRow)
        return;
    int target = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        DragRow *r = m_rows.at(i);
        if (r == m_dragRow)
            continue;
        const QPoint center = r->mapToGlobal(QPoint(r->width() / 2, r->height() / 2));
        if (globalPos.y() > center.y())
            ++target;
    }
    const int old = m_rows.indexOf(m_dragRow);
    if (old < 0 || target == old)
        return;
    m_layout->removeWidget(m_dragRow);
    m_rows.removeAt(old);
    target = qBound(0, target, m_rows.size());
    m_rows.insert(target, m_dragRow);
    m_layout->insertWidget(target, m_dragRow);
    m_dragRow->raise();
    m_layout->activate();
}

void ReorderableRows::autoScroll()
{
    if (!m_dragRow)
        return;
    QScrollArea *scroll = nullptr;
    QWidget *w = parentWidget();
    while (w && !scroll) {
        scroll = qobject_cast<QScrollArea *>(w);
        w = w->parentWidget();
    }
    if (!scroll)
        return;
    const QPoint vpTopLeft = scroll->viewport()->mapToGlobal(QPoint(0, 0));
    const QRect vpRect(vpTopLeft, scroll->viewport()->size());
    const int margin = 44;
    int dy = 0;
    if (m_lastGlobalPos.y() < vpRect.top() + margin)
        dy = -14;
    else if (m_lastGlobalPos.y() > vpRect.bottom() - margin)
        dy = 14;
    if (dy == 0)
        return;
    QScrollBar *bar = scroll->verticalScrollBar();
    const int oldValue = bar->value();
    bar->setValue(oldValue + dy);
    if (bar->value() != oldValue) {
        m_layout->activate();
        reorderTo(m_lastGlobalPos);
    }
}

} // namespace

ReadingPage::ReadingPage(Database *database, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
{
    const QDate today = QDate::currentDate();
    m_reportMonth = QDate(today.year(), today.month(), 1);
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
    titleCol->addWidget(makeLabel(L10n::ui(QStringLiteral("阅读")), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(L10n::ui(QStringLiteral("继续上次的进度 · 漫画和小说都在同一个阅读空间里")),
                                  QStringLiteral("PageSub"), canvas));
    header->addLayout(titleCol);
    header->addStretch(1);

    auto *chips = new QWidget(canvas);
    auto *chipLay = new QHBoxLayout(chips);
    chipLay->setContentsMargins(0, 0, 0, 0);
    chipLay->setSpacing(2);
    struct ChipDef { QString label; std::optional<BookType> type; };
    const QList<ChipDef> chipDefs = {
        { L10n::ui(QStringLiteral("全部")), std::nullopt },
        { L10n::ui(QStringLiteral("漫画")), BookType::Comic },
        { L10n::ui(QStringLiteral("小说")), BookType::Novel },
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

bool ReadingPage::addMostRecentToReadingList()
{
    if (!m_database || !m_database->isOpen()) {
        emit messageRequested(L10n::ui(QStringLiteral("书库数据库未打开，无法加入待读")));
        return false;
    }
    QString error;
    const QList<ContinueEntry> entries = queryContinue(&error);
    if (entries.isEmpty()) {
        emit messageRequested(error.isEmpty()
                              ? L10n::ui(QStringLiteral("当前没有正在阅读的书；先从书架打开一本书开始阅读吧"))
                              : L10n::ui(QStringLiteral("读取继续阅读失败：%1")).arg(error));
        return false;
    }
    const qint64 bookId = entries.first().summary.book.id;
    const QString title = entries.first().summary.book.title;
    ReadingDao reading(*m_database);
    if (reading.isInReadingList(bookId)) {
        emit messageRequested(L10n::ui(QStringLiteral("《%1》已经在待读清单里了")).arg(title));
        return true;
    }
    if (!reading.addToReadingList(bookId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("加入待读失败：%1")).arg(error));
        return false;
    }
    emit messageRequested(L10n::ui(QStringLiteral("已加入待读清单：《%1》")).arg(title));
    reloadKeepingScroll();
    return true;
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
            *error = L10n::ui(QStringLiteral("书库数据库未打开"));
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
            *error = L10n::ui(QStringLiteral("书库数据库未打开"));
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
            *error = L10n::ui(QStringLiteral("书库数据库未打开"));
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
        m_bodyLayout->addWidget(makeErrorCard(L10n::ui(QStringLiteral("阅读页暂时读不到书库")),
                                              L10n::ui(QStringLiteral("书库数据库未打开，请检查书库位置后重启应用。")),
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

    StatsData stats;
    stats.daily14 = series;
    stats.todaySeconds = todaySeconds;
    stats.last7Seconds = last7Seconds;
    stats.totalSeconds = qMax<qint64>(0, totalSeconds);
    stats.sessionCount = qMax(0, sessionCount);

    // 热力图：按周一对齐，往前 52 周 + 本周，共 53 列
    const QDate currentMonday = today.addDays(-(today.dayOfWeek() - 1));
    stats.heatStart = currentMonday.addDays(-(kHeatmapWeeks - 1) * 7);
    stats.heatEnd = today;
    const qint64 heatSince = QDateTime(stats.heatStart, QTime(0, 0)).toSecsSinceEpoch();
    const qint64 heatUntil = QDateTime(today.addDays(1), QTime(0, 0)).toSecsSinceEpoch();
    const QList<DailyReadingStat> heatRaw = reading.durationByDayRangeFor(
                heatSince, heatUntil, m_typeFilter, &statError);
    for (const DailyReadingStat &stat : heatRaw) {
        const QDate day = QDate::fromString(stat.day, QStringLiteral("yyyy-MM-dd"));
        if (day.isValid())
            stats.heatmap.insert(day, stat.seconds);
    }

    // 24 小时时段分布：统计全部历史（按当前类型筛选）
    stats.hours = reading.durationByHourFor(0, 0, m_typeFilter, &statError);

    // 月报：默认当月，可向前翻看历史月份；不能翻到未来月份
    const QDate currentMonth(today.year(), today.month(), 1);
    if (!m_reportMonth.isValid() || m_reportMonth > currentMonth)
        m_reportMonth = currentMonth;
    stats.monthStart = m_reportMonth;
    const QDate nextMonth = m_reportMonth.addMonths(1);
    const qint64 monthSince = QDateTime(m_reportMonth, QTime(0, 0)).toSecsSinceEpoch();
    const qint64 monthUntil = QDateTime(nextMonth, QTime(0, 0)).toSecsSinceEpoch();
    stats.monthDaily = reading.durationByDayRangeFor(monthSince, monthUntil, m_typeFilter, &statError);
    stats.monthTop = reading.topBooksFor(monthSince, monthUntil, m_typeFilter, kMonthTopBooks, &statError);

    buildContinueSection(continueEntries, continueError);
    buildListsRow(readingList, listError, history, historyError);
    buildStatsSection(stats, statError);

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
    head->addWidget(makeLabel(L10n::ui(QStringLiteral("继续阅读")), QStringLiteral("SectionTitle"), m_bodyHost));
    head->addSpacing(8);
    head->addWidget(makeLabel(L10n::ui(QStringLiteral("按最近阅读时间排序 · 点击卡片直接开始阅读")),
                              QStringLiteral("SectionHint"), m_bodyHost));
    head->addStretch(1);
    m_bodyLayout->addLayout(head);

    if (!error.isEmpty()) {
        m_bodyLayout->addWidget(makeErrorCard(L10n::ui(QStringLiteral("读取继续阅读失败")), error, m_bodyHost));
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
        col->addWidget(makeLabel(L10n::ui(QStringLiteral("还没有阅读进度")), QStringLiteral("CardTitle"), card));
        col->addWidget(makeLabel(L10n::ui(QStringLiteral("从书架挑一本开始阅读，读过的书会按最近进度出现在这里。")),
                                 QStringLiteral("SectionHint"), card));
        col->addStretch(1);
        hl->addLayout(col, 1);
        auto *goShelfBtn = new QPushButton(L10n::ui(QStringLiteral("去书架挑一本")), card);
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
        card->setToolTip(L10n::ui(QStringLiteral("查看《%1》的简介")).arg(book.title));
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
    wantHead->addWidget(makeLabel(L10n::ui(QStringLiteral("待读清单")), QStringLiteral("SectionTitle"), wantCard));
    wantHead->addWidget(makeLabel(L10n::ui(QStringLiteral("共 %1 本")).arg(list.size()), QStringLiteral("SectionHint"), wantCard));
    wantHead->addStretch(1);
    wantHead->addWidget(makeLabel(L10n::ui(QStringLiteral("按住拖动排序 · 点 × 移出")),
                                  QStringLiteral("SectionHint"), wantCard));
    wantLay->addLayout(wantHead);

    if (!listError.isEmpty()) {
        auto *err = makeLabel(L10n::ui(QStringLiteral("读取待读清单失败：%1")).arg(listError),
                              QStringLiteral("SectionHint"), wantCard);
        err->setWordWrap(true);
        wantLay->addWidget(err);
    } else if (list.isEmpty()) {
        wantLay->addStretch(1);
        auto *emptyTitle = makeLabel(L10n::ui(QStringLiteral("待读清单是空的")), QStringLiteral("CardTitle"), wantCard);
        emptyTitle->setAlignment(Qt::AlignCenter);
        wantLay->addWidget(emptyTitle);
        auto *emptyHint = makeLabel(L10n::ui(QStringLiteral("在简介页点「加入待读」，或用顶部「添加待读」从书库里挑一本。")),
                                    QStringLiteral("SectionHint"), wantCard);
        emptyHint->setAlignment(Qt::AlignCenter);
        emptyHint->setWordWrap(true);
        wantLay->addWidget(emptyHint);
        wantLay->addStretch(1);
    } else {
        const int shown = m_listExpanded ? list.size() : qMin(kMaxListRows, list.size());
        auto *rowsHost = new ReorderableRows(wantCard);
        for (int i = 0; i < shown; ++i) {
            const ReadingListEntry &entry = list.at(i);
            auto *row = new DragRow(entry.book.id, rowsHost);
            row->setObjectName(QStringLiteral("ReadingRow"));
            row->setFixedHeight(60);
            row->setToolTip(L10n::ui(QStringLiteral("点击继续阅读 · 按住拖动调整顺序")));
            auto *rl = new QHBoxLayout(row);
            rl->setContentsMargins(4, 4, 6, 4);
            rl->setSpacing(8);
            rl->addWidget(new DragGrip(row), 0, Qt::AlignVCenter);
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
            removeBtn->setToolTip(L10n::ui(QStringLiteral("移出待读清单")));
            const qint64 bookId = entry.book.id;
            connect(removeBtn, &QToolButton::clicked, this, [this, bookId] {
                if (!m_database || !m_database->isOpen())
                    return;
                QString error;
                if (!ReadingDao(*m_database).removeFromReadingList(bookId, &error)) {
                    emit messageRequested(L10n::ui(QStringLiteral("移出待读清单失败：%1")).arg(error));
                    return;
                }
                reloadKeepingScroll();
                emit messageRequested(L10n::ui(QStringLiteral("已移出待读清单")));
            });
            rl->addWidget(removeBtn, 0, Qt::AlignVCenter);

            connect(row, &DragRow::clicked, this, &ReadingPage::readRequested);
            rowsHost->addRow(row);
        }

        // 未展开时，隐藏的尾部保持原顺序接在可见行后面；筛选了漫画/小说时，
        // 另一种类型的书在全局顺序里的位置不动，只替换可见书所在的槽位。
        QList<qint64> hiddenTail;
        for (int i = shown; i < list.size(); ++i)
            hiddenTail.append(list.at(i).book.id);
        connect(rowsHost, &ReorderableRows::orderChanged, this,
                [this, hiddenTail](const QList<qint64> &visibleIds) {
            if (!m_database || !m_database->isOpen())
                return;
            QList<qint64> newVisible = visibleIds;
            newVisible.append(hiddenTail);
            QSet<qint64> visibleSet;
            for (qint64 id : newVisible)
                visibleSet.insert(id);
            ReadingDao dao(*m_database);
            const QList<ReadingListItem> current = dao.readingList();
            QList<qint64> merged;
            int k = 0;
            for (const ReadingListItem &item : current) {
                if (visibleSet.contains(item.bookId)) {
                    if (k < newVisible.size())
                        merged.append(newVisible.at(k++));
                } else {
                    merged.append(item.bookId);
                }
            }
            while (k < newVisible.size())
                merged.append(newVisible.at(k++));
            QString error;
            if (!dao.reorderReadingList(merged, &error)) {
                emit messageRequested(L10n::ui(QStringLiteral("待读排序保存失败：%1")).arg(error));
                reloadKeepingScroll();
                return;
            }
            reloadKeepingScroll();
            emit messageRequested(L10n::ui(QStringLiteral("待读顺序已更新")));
        });
        wantLay->addWidget(rowsHost);

        if (list.size() > kMaxListRows) {
            auto *toggleBtn = new QPushButton(
                    m_listExpanded ? L10n::ui(QStringLiteral("收起待读清单"))
                                   : L10n::ui(QStringLiteral("展开全部（还有 %1 本）")).arg(list.size() - kMaxListRows),
                    wantCard);
            toggleBtn->setObjectName(QStringLiteral("GhostBtn"));
            toggleBtn->setCursor(Qt::PointingHandCursor);
            toggleBtn->setFocusPolicy(Qt::NoFocus);
            toggleBtn->setFixedHeight(28);
            connect(toggleBtn, &QPushButton::clicked, this, [this] {
                m_listExpanded = !m_listExpanded;
                reloadKeepingScroll();
            });
            wantLay->addWidget(toggleBtn, 0, Qt::AlignHCenter);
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
    histHead->addWidget(makeLabel(L10n::ui(QStringLiteral("阅读历史")), QStringLiteral("SectionTitle"), histCard));
    histHead->addWidget(makeLabel(Theme::privacyEnabled() ? L10n::ui(QStringLiteral("已隐藏"))
                                                           : L10n::ui(QStringLiteral("最近 %1 条")).arg(history.size()),
                                  QStringLiteral("SectionHint"), histCard));
    histHead->addStretch(1);
    histHead->addWidget(makeLabel(L10n::ui(QStringLiteral("每次阅读一条时间轴记录")), QStringLiteral("SectionHint"), histCard));
    histLay->addLayout(histHead);

    if (Theme::privacyEnabled()) {
        histLay->addStretch(1);
        auto *privTitle = makeLabel(L10n::ui(QStringLiteral("隐私模式已开启")), QStringLiteral("CardTitle"), histCard);
        privTitle->setAlignment(Qt::AlignCenter);
        histLay->addWidget(privTitle);
        auto *privHint = makeLabel(L10n::ui(QStringLiteral("阅读历史已隐藏；关闭隐私模式后恢复显示。")),
                                   QStringLiteral("SectionHint"), histCard);
        privHint->setAlignment(Qt::AlignCenter);
        privHint->setWordWrap(true);
        histLay->addWidget(privHint);
        histLay->addStretch(1);
    } else if (!historyError.isEmpty()) {
        auto *err = makeLabel(L10n::ui(QStringLiteral("读取阅读历史失败：%1")).arg(historyError),
                              QStringLiteral("SectionHint"), histCard);
        err->setWordWrap(true);
        histLay->addWidget(err);
    } else if (history.isEmpty()) {
        histLay->addStretch(1);
        auto *emptyTitle = makeLabel(L10n::ui(QStringLiteral("还没有阅读记录")), QStringLiteral("CardTitle"), histCard);
        emptyTitle->setAlignment(Qt::AlignCenter);
        histLay->addWidget(emptyTitle);
        auto *emptyHint = makeLabel(L10n::ui(QStringLiteral("开始阅读后，每次阅读的时间、读到的位置和时长会出现在这里。")),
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
            row->setToolTip(L10n::ui(QStringLiteral("查看《%1》的简介")).arg(item.bookTitle));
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
                parts << L10n::ui(QStringLiteral("已读 %1%")).arg(pct);
            if (entry.durationSeconds > 0)
                parts << L10n::ui(QStringLiteral("阅读 %1")).arg(formatDurationShort(entry.durationSeconds));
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
            histLay->addWidget(makeLabel(L10n::ui(QStringLiteral("仅显示最近 %1 条 · 共 %2 条")).arg(shown).arg(history.size()),
                                         QStringLiteral("SectionHint"), histCard));
        }
        histLay->addStretch(1);
    }
    twoCol->addWidget(histCard, 1);
    m_bodyLayout->addLayout(twoCol);
}

void ReadingPage::buildStatsSection(const StatsData &stats, const QString &error)
{
    // 旧页面重建时先摘掉指向旧布局的指针，避免 resize 时访问已销毁的布局
    m_statsBottomRow = nullptr;
    m_statsStacked = false;
    auto *statCard = new QFrame(m_bodyHost);
    statCard->setObjectName(QStringLiteral("Card"));
    auto *statLay = new QVBoxLayout(statCard);
    statLay->setContentsMargins(20, 18, 20, 18);
    statLay->setSpacing(12);

    const QString scopeText = m_typeFilter.has_value() ? typeText(*m_typeFilter) : L10n::ui(QStringLiteral("全部"));
    auto *head = new QHBoxLayout;
    head->addWidget(makeLabel(L10n::ui(QStringLiteral("阅读统计")), QStringLiteral("SectionTitle"), statCard));
    head->addSpacing(8);
    head->addWidget(makeLabel(L10n::ui(QStringLiteral("最近 14 天 · %1")).arg(scopeText),
                              QStringLiteral("SectionHint"), statCard));
    head->addStretch(1);
    statLay->addLayout(head);

    if (!error.isEmpty()) {
        auto *err = makeLabel(L10n::ui(QStringLiteral("读取阅读统计失败：%1")).arg(error),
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
        { L10n::ui(QStringLiteral("今日阅读")), formatDurationShort(stats.todaySeconds) },
        { L10n::ui(QStringLiteral("近 7 天")), formatDurationShort(stats.last7Seconds) },
        { L10n::ui(QStringLiteral("累计阅读")), formatDurationShort(stats.totalSeconds) },
        { L10n::ui(QStringLiteral("阅读次数")), L10n::ui(QStringLiteral("%1 次")).arg(stats.sessionCount) },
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
    for (const DailyReadingStat &stat : stats.daily14)
        maxSeconds = qMax(maxSeconds, stat.seconds);

    const QString todayKey = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    auto *chartHost = new QWidget(statCard);
    auto *chartLay = new QHBoxLayout(chartHost);
    chartLay->setContentsMargins(0, 4, 0, 0);
    chartLay->setSpacing(6);
    for (const DailyReadingStat &stat : stats.daily14) {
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

    if (stats.sessionCount <= 0) {
        statLay->addWidget(makeLabel(L10n::ui(QStringLiteral("还没有阅读记录；开始阅读后这里会自动累计时长并按天显示。")),
                                     QStringLiteral("SectionHint"), statCard));
    }
    m_bodyLayout->addWidget(statCard);

    // ---------- 阅读热力图（近 12 个月） ----------
    auto *heatCard = new QFrame(m_bodyHost);
    heatCard->setObjectName(QStringLiteral("Card"));
    auto *heatLay = new QVBoxLayout(heatCard);
    heatLay->setContentsMargins(20, 16, 20, 14);
    heatLay->setSpacing(8);

    auto *heatHead = new QHBoxLayout;
    heatHead->setSpacing(8);
    heatHead->addWidget(makeLabel(L10n::ui(QStringLiteral("阅读热力图")), QStringLiteral("SectionTitle"), heatCard));
    heatHead->addWidget(makeLabel(L10n::ui(QStringLiteral("近 12 个月 · %1")).arg(scopeText),
                                  QStringLiteral("SectionHint"), heatCard));
    heatHead->addStretch(1);
    heatHead->addWidget(makeLabel(L10n::ui(QStringLiteral("按每天阅读时长着色 · 悬停查看")),
                                  QStringLiteral("SectionHint"), heatCard));
    heatLay->addLayout(heatHead);

    auto *heat = new HeatmapWidget(heatCard);
    heat->setData(stats.heatStart, stats.heatEnd, stats.heatmap);
    heatLay->addWidget(heat);
    m_bodyLayout->addWidget(heatCard);

    // ---------- 底部两栏：左 24 小时时段分布 / 右 月报（窄窗口时上下堆叠） ----------
    auto *bottomRow = new QBoxLayout(QBoxLayout::LeftToRight);
    bottomRow->setSpacing(16);
    m_statsBottomRow = bottomRow;

    auto *hourCard = new QFrame(m_bodyHost);
    hourCard->setObjectName(QStringLiteral("Card"));
    auto *hourLay = new QVBoxLayout(hourCard);
    hourLay->setContentsMargins(20, 18, 20, 18);
    hourLay->setSpacing(10);

    auto *hourHead = new QHBoxLayout;
    hourHead->setSpacing(8);
    hourHead->addWidget(makeLabel(L10n::ui(QStringLiteral("阅读时段分布")), QStringLiteral("SectionTitle"), hourCard));
    hourHead->addWidget(makeLabel(L10n::ui(QStringLiteral("全部记录 · 按小时汇总")),
                                  QStringLiteral("SectionHint"), hourCard));
    hourHead->addStretch(1);
    hourLay->addLayout(hourHead);

    auto *hourWidget = new HourDistributionWidget(hourCard);
    hourWidget->setData(stats.hours);
    hourLay->addWidget(hourWidget);

    if (hourWidget->totalSeconds() > 0 && hourWidget->peakHour() >= 0) {
        const int peak = hourWidget->peakHour();
        const int pct = int(qRound(hourWidget->peakHourSeconds() * 100.0
                                   / double(hourWidget->totalSeconds())));
        hourLay->addWidget(makeLabel(
                L10n::ui(QStringLiteral("最常在 %1:00–%2:00 阅读 · 占全部时长的 %3%"))
                    .arg(peak, 2, 10, QLatin1Char('0'))
                    .arg((peak + 1) % 24, 2, 10, QLatin1Char('0'))
                    .arg(pct),
                QStringLiteral("SectionHint"), hourCard));
    } else {
        hourLay->addWidget(makeLabel(L10n::ui(QStringLiteral("还没有阅读时段数据；开始阅读后这里会显示你最常读书的时间。")),
                                     QStringLiteral("SectionHint"), hourCard));
    }
    hourLay->addStretch(1);
    bottomRow->addWidget(hourCard, 1);

    // ---------- 月报 ----------
    auto *monthCard = new QFrame(m_bodyHost);
    monthCard->setObjectName(QStringLiteral("Card"));
    auto *monthLay = new QVBoxLayout(monthCard);
    monthLay->setContentsMargins(20, 18, 20, 18);
    monthLay->setSpacing(10);

    qint64 monthSeconds = 0;
    int monthSessions = 0;
    int activeDays = 0;
    int longestStreak = 0;
    int currentStreak = 0;
    QHash<QString, DailyReadingStat> monthByDay;
    for (const DailyReadingStat &stat : stats.monthDaily)
        monthByDay.insert(stat.day, stat);
    const QDate monthEnd = stats.monthStart.addMonths(1).addDays(-1);
    for (QDate day = stats.monthStart; day <= monthEnd; day = day.addDays(1)) {
        const auto it = monthByDay.constFind(day.toString(QStringLiteral("yyyy-MM-dd")));
        const qint64 secs = it != monthByDay.constEnd() ? qMax<qint64>(0, it->seconds) : 0;
        const int sess = it != monthByDay.constEnd() ? qMax(0, it->sessions) : 0;
        monthSeconds += secs;
        monthSessions += sess;
        if (sess > 0 || secs > 0) {
            ++activeDays;
            ++currentStreak;
            longestStreak = qMax(longestStreak, currentStreak);
        } else {
            currentStreak = 0;
        }
    }
    const qint64 avgPerDay = activeDays > 0 ? monthSeconds / activeDays : 0;

    auto *monthHead = new QHBoxLayout;
    monthHead->setSpacing(6);
    monthHead->addWidget(makeLabel(L10n::ui(QStringLiteral("月报")), QStringLiteral("SectionTitle"), monthCard));
    monthHead->addWidget(makeLabel(monthTitleText(stats.monthStart), QStringLiteral("SectionHint"), monthCard));
    monthHead->addStretch(1);

    const QDate today = QDate::currentDate();
    const QDate currentMonth(today.year(), today.month(), 1);
    auto *prevBtn = new QToolButton(monthCard);
    prevBtn->setObjectName(QStringLiteral("MonthNavBtn"));
    prevBtn->setText(QStringLiteral("‹"));
    prevBtn->setToolTip(L10n::ui(QStringLiteral("上个月")));
    prevBtn->setFixedSize(26, 26);
    prevBtn->setCursor(Qt::PointingHandCursor);
    prevBtn->setFocusPolicy(Qt::NoFocus);
    connect(prevBtn, &QToolButton::clicked, this, [this] {
        m_reportMonth = m_reportMonth.addMonths(-1);
        reloadKeepingScroll();
    });
    monthHead->addWidget(prevBtn);

    auto *nextBtn = new QToolButton(monthCard);
    nextBtn->setObjectName(QStringLiteral("MonthNavBtn"));
    nextBtn->setText(QStringLiteral("›"));
    nextBtn->setToolTip(L10n::ui(QStringLiteral("下个月")));
    nextBtn->setFixedSize(26, 26);
    nextBtn->setCursor(Qt::PointingHandCursor);
    nextBtn->setFocusPolicy(Qt::NoFocus);
    nextBtn->setEnabled(stats.monthStart < currentMonth);
    connect(nextBtn, &QToolButton::clicked, this, [this] {
        m_reportMonth = m_reportMonth.addMonths(1);
        reloadKeepingScroll();
    });
    monthHead->addWidget(nextBtn);
    monthLay->addLayout(monthHead);

    auto *heroRow = new QHBoxLayout;
    heroRow->setSpacing(14);
    auto *heroCol = new QVBoxLayout;
    heroCol->setSpacing(2);
    heroCol->addWidget(makeLabel(formatDurationShort(monthSeconds),
                                 QStringLiteral("MonthHeroValue"), monthCard));
    heroCol->addWidget(makeLabel(L10n::ui(QStringLiteral("本月阅读时长")),
                                 QStringLiteral("MonthHeroLabel"), monthCard));
    heroRow->addLayout(heroCol);

    auto *monthDetailCol = new QVBoxLayout;
    monthDetailCol->setSpacing(4);
    monthDetailCol->addStretch(1);
    monthDetailCol->addWidget(makeLabel(
            monthSessions > 0
                ? L10n::ui(QStringLiteral("阅读 %1 天 · %2 次")).arg(activeDays).arg(monthSessions)
                : L10n::ui(QStringLiteral("这个月还没有阅读记录")),
            QStringLiteral("RowTitle"), monthCard));
    monthDetailCol->addWidget(makeLabel(
            monthSessions > 0
                ? L10n::ui(QStringLiteral("日均 %1 · 最长连续 %2 天"))
                      .arg(formatDurationShort(avgPerDay)).arg(longestStreak)
                : L10n::ui(QStringLiteral("读一点就会记在这里，也可以翻看之前的月份")),
            QStringLiteral("SectionHint"), monthCard));
    monthDetailCol->addStretch(1);
    heroRow->addLayout(monthDetailCol, 1);
    monthLay->addLayout(heroRow);

    if (!stats.monthTop.isEmpty()) {
        monthLay->addWidget(makeLabel(L10n::ui(QStringLiteral("本月常读")), QStringLiteral("GroupLabel"), monthCard));
        const qint64 topSeconds = qMax<qint64>(1, stats.monthTop.first().seconds);
        for (int i = 0; i < stats.monthTop.size(); ++i) {
            const ReadingBookStat &bookStat = stats.monthTop.at(i);
            auto *row = new ClickableCard(bookStat.bookId, monthCard);
            row->setObjectName(QStringLiteral("ReadingRow"));
            row->setFixedHeight(42);
            row->setToolTip(L10n::ui(QStringLiteral("继续阅读《%1》")).arg(bookStat.title));
            auto *rl = new QVBoxLayout(row);
            rl->setContentsMargins(4, 3, 4, 3);
            rl->setSpacing(4);
            auto *topLine = new QHBoxLayout;
            topLine->setSpacing(8);
            auto *rank = makeLabel(QString::number(i + 1), QStringLiteral("MonthRank"), row);
            rank->setFixedWidth(14);
            makeMouseTransparent(rank);
            topLine->addWidget(rank, 0, Qt::AlignVCenter);
            auto *title = new ElidedLabel(bookStat.title, row);
            title->setObjectName(QStringLiteral("RowTitle"));
            title->setToolTip(bookStat.title);
            makeMouseTransparent(title);
            topLine->addWidget(title, 1);
            auto *dur = makeLabel(formatDurationShort(bookStat.seconds),
                                  QStringLiteral("RowMeta"), row);
            makeMouseTransparent(dur);
            topLine->addWidget(dur, 0, Qt::AlignVCenter);
            rl->addLayout(topLine);
            auto *bar = new QProgressBar(row);
            bar->setObjectName(QStringLiteral("Progress"));
            bar->setRange(0, 100);
            bar->setValue(qBound(0, int(qRound(bookStat.seconds * 100.0 / double(topSeconds))), 100));
            bar->setTextVisible(false);
            bar->setFixedHeight(4);
            bar->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            rl->addWidget(bar);
            connect(row, &ClickableCard::clicked, this, &ReadingPage::readRequested);
            monthLay->addWidget(row);
        }
    } else if (monthSessions > 0) {
        monthLay->addWidget(makeLabel(L10n::ui(QStringLiteral("这个月还没有按书记录的阅读时长")),
                                     QStringLiteral("SectionHint"), monthCard));
    }

    bottomRow->addWidget(monthCard, 1);
    m_bodyLayout->addLayout(bottomRow);
    updateStatsResponsive();
}

void ReadingPage::resizeEvent(QResizeEvent *event)
{
    QScrollArea::resizeEvent(event);
    updateStatsResponsive();
}

void ReadingPage::updateStatsResponsive()
{
    if (!m_statsBottomRow)
        return;
    // 用滚动区自身宽度判断（不受滚动条出现 / 消失影响，避免临界宽度反复切换）
    const bool stacked = width() < 1120;
    const QBoxLayout::Direction dir = stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (m_statsBottomRow->direction() != dir)
        m_statsBottomRow->setDirection(dir);
    m_statsStacked = stacked;
}

#include "ReadingPage.moc"
