#include "ShelfPage.h"

#include "../PaperDialog.h"
#include "../CoverCache.h"
#include "../CoverPlaceholder.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/CoverDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/OrganizationDao.h"
#include "data/ReadingDao.h"
#include "import/MetadataTools.h"
#include "import/ZipArchive.h"
#include "import/ImportService.h"
#include "app/AppSettings.h"

#include <QApplication>
#include <QAbstractButton>
#include <QBoxLayout>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QDateTime>
#include <QDialog>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QResizeEvent>
#include <QScrollArea>
#include "../L10n.h"
namespace {

// 从标题里识别集号（第 3 话 / Ch03 / Vol.2 / 末尾数字），用于合并时按集号排序
int parseEpisodeNumToken(const QString &raw)
{
    if (raw.isEmpty())
        return 0;
    bool ok = false;
    const int n = raw.toInt(&ok);
    if (ok)
        return n;
    static const QString digits = QStringLiteral("零一二三四五六七八九");
    int total = 0;
    int current = 0;
    for (const QChar &ch : raw) {
        const int d = digits.indexOf(ch);
        if (d >= 0) {
            current = d;
            continue;
        }
        if (ch == QChar(u'十')) {
            total += (current == 0 ? 1 : current) * 10;
            current = 0;
        } else if (ch == QChar(u'百')) {
            total += (current == 0 ? 1 : current) * 100;
            current = 0;
        } else if (ch == QChar(u'千')) {
            total += (current == 0 ? 1 : current) * 1000;
            current = 0;
        } else if (ch == QChar(u'两')) {
            current = 2;
        }
    }
    return total + current;
}

int episodeNumberInTitle(const QString &title)
{
    static const QRegularExpression ch(QStringLiteral("(?i)\\b(?:ch|chapter|chap|ep|episode|vol|volume|part|book|no)\\.?\\s*[-_ ]?\\s*(\\d{1,4})\\b"));
    QRegularExpressionMatch m = ch.match(title);
    if (m.hasMatch())
        return m.captured(1).toInt();
    static const QRegularExpression zh(QStringLiteral("第\\s*([0-9零一二三四五六七八九十百千两]+)\\s*[话話章回集卷部册冊篇]"));
    m = zh.match(title);
    if (m.hasMatch())
        return parseEpisodeNumToken(m.captured(1));
    static const QRegularExpression tail(QStringLiteral("(?:^|[\\s._\\-])(\\d{1,4})\\s*$"));
    m = tail.match(title.trimmed());
    if (m.hasMatch())
        return m.captured(1).toInt();
    return 0;
}

// 去掉标题里的集号与语言标签，得到系列名候选
QString baseTitleWithoutEpisode(const QString &title)
{
    QString s = title.trimmed();
    static const QRegularExpression patterns[] = {
        QRegularExpression(QStringLiteral("(?i)(?:^|[\\s._\\-]+)(?:ch|chapter|chap|ep|episode|vol|volume|part|book|no)\\.?\\s*[-_ ]?\\s*\\d{1,4}(?:\\.\\d+)?(?:[-_][a-z]{2,3})?(?=$|[\\s._\\-])")),
        QRegularExpression(QStringLiteral("[\\s._\\-]*第\\s*[0-9零一二三四五六七八九十百千两]+\\s*[话話章回集卷部册冊篇]")),
        QRegularExpression(QStringLiteral("(?i)[\\s._\\-]+(?:v|ver)\\.?\\d{1,4}$")),
        // 末尾的纯数字编号（如 xkcd_Geek_Collection_01 / 第01卷…）：不剥掉的话
        // 多个编号只有最后一位不同，公共前缀会剩个 _0 这种残尾
        QRegularExpression(QStringLiteral("[\\s._\\-]+\\d{1,4}$")),
    };
    for (const QRegularExpression &re : patterns)
        s.remove(re);
    static const QRegularExpression lang(QStringLiteral("(?i)[\\s._\\-]+(?:eng|english|jpn|jp|japanese|chs|cht|zh|cn|raw|scan|scans|digital|webrip|cbz)$"));
    while (lang.match(s).hasMatch())
        s.remove(lang);
    s.replace(QRegularExpression(QStringLiteral("[\\s._\\-]+$")), QString());
    s.replace(QRegularExpression(QStringLiteral("^[\\s._\\-]+")), QString());
    return s.trimmed();
}

// 多个分集自动生成系列名：取去掉集号后的最长公共前缀；无信息时退回“合集”
QString deriveMergedTitle(const QList<Book> &books)
{
    QStringList cleaned;
    for (const Book &b : books) {
        const QString base = baseTitleWithoutEpisode(b.title);
        if (!base.isEmpty())
            cleaned << base;
    }
    if (cleaned.isEmpty())
        return QStringLiteral("分集");
    QString common = cleaned.first();
    for (int i = 1; i < cleaned.size(); ++i) {
        const QString &other = cleaned.at(i);
        int n = 0;
        while (n < common.size() && n < other.size() && common.at(n) == other.at(n))
            ++n;
        common.truncate(n);
    }
    common.replace(QRegularExpression(QStringLiteral("[\\s._\\-]+$")), QString());
    if (common.trimmed().size() < 2)
        common = cleaned.first();
    return common.trimmed();
}

} // namespace

#include <QDialog>
#include <QDir>
#include <QEasingCurve>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHash>
#include <QPropertyAnimation>
#include <QRegularExpression>
#include <QShowEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSqlError>
#include <QSqlQuery>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

void makeMouseTransparent(QWidget *w);

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kMaxContentWidth = 1120;
constexpr int kGridColumns = 4;
constexpr int kSidebarWidth = 188;
constexpr int kSidebarCollapsedWidth = 46;

QString paperMenuStyle()
{
    return QStringLiteral(R"QSS(
        QMenu {
            background: #fbfaf6;
            border: 1px solid #e1dcd0;
            padding: 6px;
            color: #1c1a15;
            font-family: "Microsoft YaHei UI";
            font-size: 12px;
        }
        QMenu::item { padding: 7px 26px 7px 12px; border-radius: 4px; }
        QMenu::item:selected { background: #efe6d9; }
        QMenu::item:disabled { color: #a39b8c; }
        QMenu::separator { height: 1px; background: #e9e5da; margin: 5px 8px; }
    )QSS");
}

QString typeText(BookType type)
{
    return type == BookType::Novel ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"));
}

QString kindText(FileKind kind)
{
    switch (kind) {
    case FileKind::Folder: return L10n::ui(QStringLiteral("文件夹"));
    case FileKind::Zip:    return QStringLiteral("ZIP");
    case FileKind::Cbz:    return QStringLiteral("CBZ");
    case FileKind::Txt:    return QStringLiteral("TXT");
    case FileKind::Epub:   return QStringLiteral("EPUB");
    default:               return L10n::ui(QStringLiteral("文件"));
    }
}

QString entryMetaText(const ShelfPage::ShelfEntry &entry)
{
    const Book &book = entry.summary.book;
    QStringList parts;
    if (book.type == BookType::Novel) {
        if (entry.summary.finished)
            parts << L10n::ui(QStringLiteral("小说 · 已读完"));
        else if (entry.summary.percent > 0.0)
            parts << L10n::ui(QStringLiteral("小说 · 已读 %1%")).arg(qRound(entry.summary.percent));
        else
            parts << L10n::ui(QStringLiteral("小说 · 未读"));
    } else {
        if (entry.fileCount > 1)
            parts << L10n::ui(QStringLiteral("%1 · 分集 %2 集")).arg(kindText(entry.fileKind)).arg(entry.fileCount);
        else if (entry.pageCount > 0)
            parts << L10n::ui(QStringLiteral("%1 · %2 页")).arg(kindText(entry.fileKind)).arg(entry.pageCount);
        else
            parts << kindText(entry.fileKind);
        if (entry.summary.finished)
            parts << L10n::ui(QStringLiteral("已读完"));
        else if (entry.summary.percent > 0.0)
            parts << L10n::ui(QStringLiteral("已读 %1%")).arg(qRound(entry.summary.percent));
    }
    if (book.favoriteLevel > 0)
        parts << QStringLiteral("★ %1").arg(book.favoriteLevel);
    return parts.join(QStringLiteral(" · "));
}

// 与简介页封面框（236×332）一致的默认封面长宽比：宽 : 高 = 236 : 332
constexpr qreal kCoverHeightRatio = 332.0 / 236.0;

/** 书架网格封面格：固定在默认封面比例，高度由 ShelfPage::updateCoverHeights 按列宽统一联动 */
class CoverTile : public QWidget
{
    Q_OBJECT
public:
    explicit CoverTile(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
};

/** 分组堆叠封面：一本书占一个卡片位置，同组多本书叠在一起，右上角显示「N 本」 */
class GroupCoverTile : public CoverTile
{
public:
    GroupCoverTile(const QList<ShelfPage::ShelfEntry> &members, QWidget *parent = nullptr)
        : CoverTile(parent)
    {
        const int layers = qMin(3, members.size());
        // 从后往前创建：m_layers[0] 最底层、m_layers.last() 最前面（第一本的封面）
        for (int i = layers - 1; i >= 0; --i) {
            const Book &book = members.at(i).summary.book;
            auto *cover = new CoverPlaceholder(book.title, this);
            if (!book.coverPath.isEmpty()) {
                const QPixmap pixmap = CoverCache::load(book.coverPath);
                if (!pixmap.isNull())
                    cover->setCoverPixmap(pixmap);
            }
            makeMouseTransparent(cover);
            m_layers.append(cover);
        }
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        CoverTile::resizeEvent(event);
        const int layers = m_layers.size();
        if (layers <= 0)
            return;
        const int step = layers >= 3 ? 7 : 9;
        const int off = (layers - 1) * step;
        const int w = qMax(1, width() - off);
        const int h = qMax(1, height() - off);
        for (int j = 0; j < layers; ++j) {
            const int shift = (layers - 1 - j) * step;
            m_layers.at(j)->setGeometry(shift, shift, w, h);
            m_layers.at(j)->raise();
        }
    }

private:
    QList<CoverPlaceholder *> m_layers;
};

/** 封面角标 / 底部细进度条（网格视图用）：叠在封面同格里，不改原封面控件 */
QWidget *makeCoverTile(const ShelfPage::ShelfEntry &entry, QWidget *parent)
{
    const Book &book = entry.summary.book;
    auto *tile = new CoverTile(parent);
    auto *grid = new QGridLayout(tile);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(0);

    auto *cover = new CoverPlaceholder(book.title, tile);
    cover->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (!book.coverPath.isEmpty()) {
        const QPixmap pixmap = CoverCache::load(book.coverPath);
        if (!pixmap.isNull())
            cover->setCoverPixmap(pixmap);
    }
    makeMouseTransparent(cover);
    grid->addWidget(cover, 0, 0);

    auto *overlay = new QWidget(tile);
    overlay->setAttribute(Qt::WA_TranslucentBackground, true);
    makeMouseTransparent(overlay);
    auto *v = new QVBoxLayout(overlay);
    v->setContentsMargins(8, 8, 8, 0);
    v->setSpacing(0);
    auto *top = new QHBoxLayout;
    top->setSpacing(4);
    if (entry.summary.finished) {
        auto *done = new QLabel(L10n::ui(QStringLiteral("已读完")), overlay);
        Theme::setStyle(done, QStringLiteral(
            "background: rgba(251,250,246,0.94); color: #6d4a2a; border-radius: 8px;"
            "padding: 1px 7px; font-size: 11px; font-weight: 600;"));
        makeMouseTransparent(done);
        top->addWidget(done);
    }
    top->addStretch(1);
    if (book.favoriteLevel > 0) {
        auto *star = new QLabel(QStringLiteral("★ %1").arg(book.favoriteLevel), overlay);
        Theme::setStyle(star, QStringLiteral(
            "background: rgba(251,250,246,0.94); color: #9a5f2f; border-radius: 8px;"
            "padding: 1px 7px; font-size: 11px; font-weight: 600;"));
        makeMouseTransparent(star);
        top->addWidget(star);
    }
    v->addLayout(top);
    v->addStretch(1);
    if (!entry.summary.finished && entry.summary.percent > 0.0) {
        auto *bar = new QProgressBar(overlay);
        bar->setObjectName(QStringLiteral("CoverProgress"));
        bar->setRange(0, 1000);
        bar->setValue(qBound(0, qRound(entry.summary.percent * 10.0), 1000));
        bar->setTextVisible(false);
        bar->setFixedHeight(4);
        Theme::setStyle(bar, QStringLiteral(
            "QProgressBar#CoverProgress { background: rgba(28,26,21,0.22); border: none; border-radius: 2px; }"
            "QProgressBar#CoverProgress::chunk { background: #d9b98c; border-radius: 2px; }"));
        makeMouseTransparent(bar);
        v->addWidget(bar);
    }
    grid->addWidget(overlay, 0, 0);
    return tile;
}

bool pathIsUnder(const QString &path, const QString &dir)
{
    if (path.trimmed().isEmpty() || dir.trimmed().isEmpty())
        return false;
    const QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString d = QDir::cleanPath(QFileInfo(dir).absoluteFilePath()) + QLatin1Char('/');
    return p.startsWith(d, Qt::CaseInsensitive);
}

/** 纸白风格的文本输入框；取消或空字符串返回空 */
QString promptText(QWidget *parent, const QString &title, const QString &label, bool *okOut = nullptr)
{
    return PaperDialog::getText(parent, title, label, okOut);
}

/** 纸白风格的二选一/列表选择框；返回 -1 表示取消 */
int promptChoice(QWidget *parent, const QString &title, const QString &label, const QStringList &items)
{
    return PaperDialog::getChoice(parent, title, label, items);
}

/** 纸白风格的确认弹窗；返回用户是否点了危险操作按钮 */
bool confirmPaper(QWidget *parent, const QString &title, const QString &text,
                  const QString &informative, const QString &okText)
{
    return PaperDialog::confirm(parent, title, text, informative, okText, true);
}

/** 纸白勾选行：自绘赭石棕圆角勾选框，替换系统原生复选框（原生外观与主题不统一） */
class PaperCheckRow : public QCheckBox
{
public:
    explicit PaperCheckRow(const QString &text, QWidget *parent = nullptr)
        : QCheckBox(text, parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(34);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void enterEvent(QEnterEvent *event) override
    {
        update();
        QCheckBox::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        update();
        QCheckBox::leaveEvent(event);
    }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        if (underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0xf4, 0xee, 0xe3));
            p.drawRoundedRect(QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5), 6, 6);
        }

        const QRectF box(12.5, (height() - 17.0) / 2.0, 17.0, 17.0);
        QPainterPath boxPath;
        boxPath.addRoundedRect(box, 4.5, 4.5);
        if (isChecked()) {
            p.fillPath(boxPath, QColor(0x9a, 0x5f, 0x2f));
            p.setPen(QPen(QColor(0xff, 0xfb, 0xf4), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath tick;
            tick.moveTo(box.left() + 4.0, box.center().y() + 0.5);
            tick.lineTo(box.center().x() - 0.5, box.bottom() - 4.2);
            tick.lineTo(box.right() - 3.8, box.top() + 4.2);
            p.drawPath(tick);
        } else {
            p.fillPath(boxPath, QColor(0xff, 0xfd, 0xf8));
            p.setPen(QPen(QColor(0xc9, 0xc2, 0xb3), 1.0));
            p.drawPath(boxPath);
        }

        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(QColor(0x1c, 0x1a, 0x15));
        const QRectF textRect = QRectF(rect()).adjusted(40, 0, -12, 0);
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                   fontMetrics().elidedText(text(), Qt::ElideRight, qRound(textRect.width())));
    }
};

/** 纸白单选行：用于「移到分组」弹窗（自绘单选圆点，语义与原生单选一致但外观统一） */
class PaperChoiceRow : public QAbstractButton
{
public:
    explicit PaperChoiceRow(const QString &text, QWidget *parent = nullptr)
        : QAbstractButton(parent)
    {
        setText(text);
        setCheckable(true);
        setAutoExclusive(true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(38);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover, true);
    }

    QSize sizeHint() const override { return QSize(260, 38); }

protected:
    void enterEvent(QEnterEvent *event) override { update(); QAbstractButton::enterEvent(event); }
    void leaveEvent(QEvent *event) override { update(); QAbstractButton::leaveEvent(event); }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::withAlpha(Theme::accent(), 24));
            p.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), 7, 7);
        } else if (underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::withAlpha(Theme::ink(), 12));
            p.drawRoundedRect(QRectF(rect()).adjusted(2, 2, -2, -2), 7, 7);
        }
        const QRectF circle(14, (height() - 16.0) / 2.0, 16, 16);
        if (isChecked()) {
            p.setPen(QPen(Theme::accent(), 1.4));
            p.setBrush(Theme::accent());
            p.drawEllipse(circle);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0xfb, 0xfa, 0xf6));
            p.drawEllipse(circle.center(), 3.4, 3.4);
        } else {
            p.setPen(QPen(Theme::withAlpha(Theme::ink(), 110), 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(circle);
        }
        QFont f = font();
        f.setPixelSize(13);
        f.setBold(isChecked());
        p.setFont(f);
        p.setPen(Theme::ink());
        const QRectF textRect = QRectF(rect()).adjusted(42, 0, -12, 0);
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                   fontMetrics().elidedText(text(), Qt::ElideRight, qRound(textRect.width())));
    }
};

/** 单行标题：自动在右侧加省略号（标题很长时不会硬截断），完整文字放到 tooltip */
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
        const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, width());
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, shown);
    }
};

/** 可点击 / 可右键的卡片容器（网格与列表共用）；批量编辑模式下右上角出现勾选圆点 */
class BookCard : public QFrame
{
    Q_OBJECT
public:
    static constexpr const char *kDragMime = "application/x-mojuan-shelf-card";

    explicit BookCard(qint64 bookId, QWidget *parent = nullptr)
        : QFrame(parent), m_bookId(bookId)
    {
        setObjectName(QStringLiteral("ShelfCard"));
        setAttribute(Qt::WA_Hover, true);
        setFocusPolicy(Qt::StrongFocus);   // 第 21 步：支持键盘 Tab / 方向键导航与可见焦点框
        setCursor(Qt::PointingHandCursor);
        setAcceptDrops(true);
        m_checkDot = new QLabel(this);
        m_checkDot->setAlignment(Qt::AlignCenter);
        m_checkDot->setFixedSize(22, 22);
        m_checkDot->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        m_checkDot->hide();
    }

    qint64 bookId() const { return m_bookId; }

    void setDropEnabled(bool on) { m_dropEnabled = on; }
    void setDropHighlight(bool on)
    {
        if (m_dropHighlight == on)
            return;
        m_dropHighlight = on;
        update();
        if (QWidget *p = parentWidget())
            p->update();
    }

    void setCheckable(bool on)
    {
        m_checkable = on;
        m_checkDot->setVisible(on);
        if (on) {
            m_checkDot->raise();
            positionCheckDot();
        }
        updateCheckDot();
        update();
    }

    void setChecked(bool on)
    {
        if (m_checked == on)
            return;
        m_checked = on;
        updateCheckDot();
        update();
    }

    bool isChecked() const { return m_checked; }

signals:
    void activated(qint64 bookId);
    void toggled(qint64 bookId);
    void menuRequested(qint64 bookId, const QPoint &globalPos);
    void cardDropped(qint64 sourceCardId);   // 有卡片被拖放到本卡片上

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QFrame::resizeEvent(event);
        positionCheckDot();
    }

    void enterEvent(QEnterEvent *event) override
    {
        m_hovered = true;
        update();
        // 顶层是分层透明窗口，高 DPI 下卡片边缘的局部重绘可能漏 1px 透明缝；
        // 让父容器一起重画（父容器铺不透明纸白）就能补上。
        if (QWidget *p = parentWidget())
            p->update();
        QFrame::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hovered = false;
        update();
        if (QWidget *p = parentWidget())
            p->update();
        QFrame::leaveEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        QFrame::focusOutEvent(event);
        update();
        if (QWidget *p = parentWidget())
            p->update();
    }

    void focusInEvent(QFocusEvent *event) override
    {
        QFrame::focusInEvent(event);
        update();
        if (QWidget *p = parentWidget())
            p->update();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        const int key = event->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
            if (m_checkable)
                emit toggled(m_bookId);
            else
                emit activated(m_bookId);
            event->accept();
            return;
        }
        if (key == Qt::Key_Menu || (key == Qt::Key_F10 && (event->modifiers() & Qt::ShiftModifier))) {
            emit menuRequested(m_bookId, mapToGlobal(QPoint(width() / 2, height() / 2)));
            event->accept();
            return;
        }
        if (key == Qt::Key_Left || key == Qt::Key_Right
                || key == Qt::Key_Up || key == Qt::Key_Down) {
            moveFocusByDirection(key);
            event->accept();
            return;
        }
        QFrame::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_pressPos = event->position().toPoint();
            m_pressActive = !m_checkable;
            m_suppressClick = false;
        }
        setFocus(Qt::MouseFocusReason);
        QFrame::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_pressActive && !m_checkable && (event->buttons() & Qt::LeftButton)) {
            const QPoint delta = event->position().toPoint() - m_pressPos;
            if (delta.manhattanLength() >= QApplication::startDragDistance()) {
                m_pressActive = false;
                m_suppressClick = true;
                auto *drag = new QDrag(this);
                auto *mime = new QMimeData;
                mime->setData(QString::fromLatin1(kDragMime), QByteArray::number(m_bookId));
                drag->setMimeData(mime);
                QPixmap shot = grab();
                if (!shot.isNull()) {
                    const QPixmap scaled = shot.scaled(qMax(1, shot.width() * 3 / 4),
                                                       qMax(1, shot.height() * 3 / 4),
                                                       Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    QPixmap ghost(scaled.size());
                    ghost.fill(Qt::transparent);
                    QPainter gp(&ghost);
                    gp.setOpacity(0.78);
                    gp.drawPixmap(0, 0, scaled);
                    gp.end();
                    drag->setPixmap(ghost);
                    drag->setHotSpot(QPoint(event->position().toPoint().x() * 3 / 8,
                                            event->position().toPoint().y() * 3 / 8));
                }
                drag->exec(Qt::MoveAction);
                return;
            }
        }
        QFrame::mouseMoveEvent(event);
    }

    void dragEnterEvent(QDragEnterEvent *event) override
    {
        const QByteArray data = event->mimeData()->data(QString::fromLatin1(kDragMime));
        bool ok = false;
        const qint64 src = data.toLongLong(&ok);
        if (!m_dropEnabled || m_checkable || !ok || src == m_bookId) {
            event->ignore();
            return;
        }
        setDropHighlight(true);
        event->acceptProposedAction();
    }

    void dragMoveEvent(QDragMoveEvent *event) override
    {
        event->acceptProposedAction();
    }

    void dragLeaveEvent(QDragLeaveEvent *event) override
    {
        setDropHighlight(false);
        QFrame::dragLeaveEvent(event);
    }

    void dropEvent(QDropEvent *event) override
    {
        setDropHighlight(false);
        const QByteArray data = event->mimeData()->data(QString::fromLatin1(kDragMime));
        bool ok = false;
        const qint64 src = data.toLongLong(&ok);
        if (!ok || src == m_bookId) {
            event->ignore();
            return;
        }
        event->acceptProposedAction();
        emit cardDropped(src);
    }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        // 照片/文字下面的纸白底必须自己铺满：顶层窗口是分层透明窗口，
        // 子控件留透明洞时局部重绘会把桌面漏出来（悬停时卡片右缘会出现 1px 黑线）。
        QPainter p(this);
        p.fillRect(rect(), Theme::paper());
        if (m_dropHighlight) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(Theme::accent(), 2));
            p.setBrush(Theme::withAlpha(Theme::accent(), 22));
            p.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 8, 8);
            p.setPen(Theme::accent());
            QFont f = font();
            f.setPixelSize(12);
            f.setBold(true);
            p.setFont(f);
            const QString hint = m_bookId < 0 ? L10n::ui(QStringLiteral("松手加入此分组"))
                                              : L10n::ui(QStringLiteral("松手与它组成分组"));
            const QRect band(0, height() - 34, width(), 34);
            p.fillRect(band, Theme::withAlpha(Theme::accent(), 215));
            p.setPen(QColor(0xfb, 0xfa, 0xf6));
            p.drawText(band, Qt::AlignCenter, hint);
            return;
        }
        if (!m_hovered && !hasFocus() && !(m_checkable && m_checked))
            return;
        p.setRenderHint(QPainter::Antialiasing, true);
        if (m_checkable && m_checked) {
            // 选中态：淡赭石底 + 描边，和主题的菜单选中色一致
            p.setPen(QPen(Theme::withAlpha(Theme::accent(), 165), 1));
            p.setBrush(Theme::withAlpha(Theme::accent(), 24));
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        } else if (m_hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(Theme::highContrastEnabled() ? Theme::wash() : QColor(28, 26, 21, 10));
            p.drawRoundedRect(rect(), 8, 8);
        }
        if (hasFocus()) {
            // 键盘焦点：2px 强调色外框，方向键在卡片间移动时始终能看清当前卡片
            p.setPen(QPen(Theme::accent(), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 8, 8);
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        m_pressActive = false;
        if (m_suppressClick) {
            m_suppressClick = false;
            QFrame::mouseReleaseEvent(event);
            return;
        }
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) {
            if (m_checkable)
                emit toggled(m_bookId);
            else
                emit activated(m_bookId);
        }
        QFrame::mouseReleaseEvent(event);
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        if (m_checkable) {
            event->accept();
            return;
        }
        emit menuRequested(m_bookId, event->globalPos());
        event->accept();
    }

private:
    void moveFocusByDirection(int key)
    {
        QWidget *host = parentWidget();
        if (!host)
            return;
        const QList<BookCard *> cards = host->findChildren<BookCard *>(QString(), Qt::FindDirectChildrenOnly);
        if (cards.size() <= 1)
            return;
        const QPoint myCenter = mapTo(host, rect().center());
        BookCard *best = nullptr;
        qreal bestScore = 1e12;
        for (BookCard *c : cards) {
            if (c == this)
                continue;
            const QPoint center = c->mapTo(host, c->rect().center());
            const int dx = center.x() - myCenter.x();
            const int dy = center.y() - myCenter.y();
            if (key == Qt::Key_Left && dx > -4) continue;
            if (key == Qt::Key_Right && dx < 4) continue;
            if (key == Qt::Key_Up && dy > -4) continue;
            if (key == Qt::Key_Down && dy < 4) continue;
            const qreal primary = (key == Qt::Key_Left || key == Qt::Key_Right) ? qAbs(dx) : qAbs(dy);
            const qreal secondary = (key == Qt::Key_Left || key == Qt::Key_Right) ? qAbs(dy) : qAbs(dx);
            const qreal score = primary + secondary * 2.2;
            if (score < bestScore) {
                bestScore = score;
                best = c;
            }
        }
        if (!best)
            return;
        QScrollArea *area = nullptr;
        for (QWidget *w = parentWidget(); w && !area; w = w->parentWidget())
            area = qobject_cast<QScrollArea *>(w);
        if (area)
            area->ensureWidgetVisible(best, 36, 72);
        best->setFocus(Qt::OtherFocusReason);
    }

    void positionCheckDot()
    {
        if (m_checkDot)
            m_checkDot->move(10, 10);
    }

    void updateCheckDot()
    {
        if (!m_checkDot)
            return;
        if (m_checked) {
            m_checkDot->setText(QStringLiteral("✓"));
            Theme::setStyle(m_checkDot, QStringLiteral(
                "QLabel { background: #9a5f2f; color: #fbfaf6; border: 1px solid #9a5f2f;"
                "border-radius: 11px; font-size: 13px; font-weight: 700; }"));
        } else {
            m_checkDot->setText(QString());
            Theme::setStyle(m_checkDot, QStringLiteral(
                "QLabel { background: rgba(251,250,246,0.94); color: #fbfaf6; border: 1px solid #b9ad9c;"
                "border-radius: 11px; font-size: 13px; font-weight: 700; }"));
        }
    }

    qint64 m_bookId = 0;
    bool m_hovered = false;
    bool m_checkable = false;
    bool m_checked = false;
    bool m_dropEnabled = false;
    bool m_dropHighlight = false;
    bool m_pressActive = false;
    bool m_suppressClick = false;
    QPoint m_pressPos;
    QLabel *m_checkDot = nullptr;
};

void makeMouseTransparent(QWidget *w)
{
    w->setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

} // namespace

ShelfPage::ShelfPage(Database *database, const QString &libraryRoot, AppSettings *settings, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
    , m_libraryRoot(libraryRoot)
    , m_settings(settings)
{
    if (m_settings)
        m_sidebarCollapsedFlag = m_settings->shelfSidebarCollapsed();
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 外层页面不再滚动：左书架、右侧导航各自拥有独立滚动条，两侧宽度与位置互不干扰
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 只让视口本身透明；裸 background 规则会级联到所有子控件，把主按钮 / 角标背景色盖掉
    viewport()->setObjectName(QStringLiteral("PageViewport"));
    viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));

    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);
    m_canvas = canvas;

    // 外层：左右弹簧 + 限宽 1000 的内层容器，书架居中
    auto *outer = new QHBoxLayout(canvas);
    outer->setContentsMargins(34, kContentTop, 34, 40);
    outer->setSpacing(0);
    outer->addStretch(1);

    auto *inner = new QWidget(canvas);
    inner->setObjectName(QStringLiteral("PageCanvas"));
    inner->setMaximumWidth(kMaxContentWidth);
    inner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    outer->addWidget(inner, 1000);
    outer->addStretch(1);

    auto *lay = new QVBoxLayout(inner);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(16);

    // ---------- 页头：标题 + 动态数量 + 类型筛选胶囊 ----------
    auto *header = new QHBoxLayout;
    header->setSpacing(12);

    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    m_pageTitle = new QLabel(L10n::ui(QStringLiteral("书架")), inner);
    m_pageTitle->setObjectName(QStringLiteral("PageTitle"));
    titleCol->addWidget(m_pageTitle);
    m_subLabel = new QLabel(L10n::ui(QStringLiteral("本地漫画与小说")), inner);
    m_subLabel->setObjectName(QStringLiteral("PageSub"));
    titleCol->addWidget(m_subLabel);

    // 分组视图复用页头：返回按钮 + 分组名 + 副标题 + 重命名/解散，不再额外占一行把卡片往下压
    m_groupBackBtn = new QPushButton(L10n::ui(QStringLiteral("← 返回书架")), inner);
    m_groupBackBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_groupBackBtn->setCursor(Qt::PointingHandCursor);
    m_groupBackBtn->setFixedHeight(30);
    m_groupBackBtn->hide();
    connect(m_groupBackBtn, &QPushButton::clicked, this, [this] { setCollectionFilterInternal(0); });
    header->addWidget(m_groupBackBtn, 0, Qt::AlignVCenter);
    header->addSpacing(2);
    header->addLayout(titleCol);
    header->addStretch(1);

    m_groupRenameBtn = new QPushButton(L10n::ui(QStringLiteral("重命名…")), inner);
    m_groupRenameBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_groupRenameBtn->setCursor(Qt::PointingHandCursor);
    m_groupRenameBtn->setFixedHeight(30);
    m_groupRenameBtn->hide();
    connect(m_groupRenameBtn, &QPushButton::clicked, this, [this] {
        if (m_collectionFilter > 0)
            editCollectionName(m_collectionFilter);
    });
    header->addWidget(m_groupRenameBtn, 0, Qt::AlignVCenter);

    m_groupDissolveBtn = new QPushButton(L10n::ui(QStringLiteral("解散分组…")), inner);
    m_groupDissolveBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_groupDissolveBtn->setCursor(Qt::PointingHandCursor);
    m_groupDissolveBtn->setFixedHeight(30);
    m_groupDissolveBtn->hide();
    connect(m_groupDissolveBtn, &QPushButton::clicked, this, [this] {
        if (m_collectionFilter > 0)
            deleteCollectionWithConfirm(m_collectionFilter);
    });
    header->addWidget(m_groupDissolveBtn, 0, Qt::AlignVCenter);
    header->addSpacing(4);

    auto *chips = new QWidget(inner);
    auto *chipLay = new QHBoxLayout(chips);
    chipLay->setContentsMargins(0, 0, 0, 0);
    chipLay->setSpacing(2);
    struct ChipDef { QString label; BookType type; };
    const QList<ChipDef> chipDefs = {
        { L10n::ui(QStringLiteral("漫画")), BookType::Comic },
        { L10n::ui(QStringLiteral("小说")), BookType::Novel },
    };
    for (const ChipDef &def : chipDefs) {
        auto *chip = new QPushButton(def.label, chips);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setAutoExclusive(true);
        chip->setChecked(m_typeFilter.has_value() && *m_typeFilter == def.type);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        const BookType type = def.type;
        connect(chip, &QPushButton::clicked, this, [this, type] { setTypeFilter(type); });
        chipLay->addWidget(chip);
        m_filterChips.append(chip);
    }
    header->addWidget(chips, 0, Qt::AlignVCenter);
    lay->addLayout(header);

    // 批量编辑操作栏（默认隐藏，点工具栏「批量编辑」后出现在标题下方）
    buildBatchBar(inner);
    lay->addWidget(m_batchBar);

    // 卡片区 + 书架导航侧栏（支持左 / 右 / 下停靠，可收起成竖条）
    m_bodyLayout = new QBoxLayout(QBoxLayout::LeftToRight);
    m_bodyLayout->setSpacing(18);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);

    auto makeInnerScroll = [](QWidget *parent) {
        auto *sa = new QScrollArea(parent);
        sa->setObjectName(QStringLiteral("PageScroll"));
        sa->setFrameShape(QFrame::NoFrame);
        sa->setWidgetResizable(true);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->viewport()->setObjectName(QStringLiteral("PageViewport"));
        sa->viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));
        return sa;
    };

    m_sidebar = new QFrame;
    m_sidebar->setObjectName(QStringLiteral("ShelfSidebar"));
    buildSidebarShell();
    m_sidebarScroll = makeInnerScroll(inner);
    m_sidebarScroll->setWidget(m_sidebar);

    m_cardsScroll = makeInnerScroll(inner);
    m_cardsHost = new QWidget;
    m_cardsHost->setObjectName(QStringLiteral("PageCanvas"));
    m_cardsHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_cardsHost->installEventFilter(this);
    m_cardsLayout = new QVBoxLayout(m_cardsHost);
    m_cardsLayout->setContentsMargins(0, 0, 0, 0);
    m_cardsLayout->setSpacing(12);
    m_cardsLayout->setAlignment(Qt::AlignTop);   // 组视图里返回栏 + 卡片紧贴顶部，不被侧栏高度拉散
    m_cardsScroll->setWidget(m_cardsHost);

    lay->addLayout(m_bodyLayout, 1);
    applySidebarLayout();   // 卡片在左、侧栏固定在右侧

    reload();
}

void ShelfPage::buildBatchBar(QWidget *parent)
{
    m_batchBar = new QFrame(parent);
    m_batchBar->setObjectName(QStringLiteral("Card"));
    auto *bl = new QHBoxLayout(m_batchBar);
    bl->setContentsMargins(14, 8, 14, 8);
    bl->setSpacing(8);

    m_batchCountLabel = new QLabel(L10n::ui(QStringLiteral("已选 0 本")), m_batchBar);
    Theme::setStyle(m_batchCountLabel, QStringLiteral("color: #865127; font-size: 12px; font-weight: 600;"));
    bl->addWidget(m_batchCountLabel);
    m_batchHintLabel = new QLabel(L10n::ui(QStringLiteral("点卡片勾选，可多选")), m_batchBar);
    m_batchHintLabel->setObjectName(QStringLiteral("SectionHint"));
    bl->addWidget(m_batchHintLabel);
    bl->addStretch(1);

    auto makeBtn = [this, bl](const QString &text, const QString &tip) {
        auto *btn = new QPushButton(text, m_batchBar);
        btn->setObjectName(QStringLiteral("GhostBtn"));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setFixedHeight(28);
        btn->setToolTip(tip);
        bl->addWidget(btn);
        return btn;
    };

    QPushButton *selectAllBtn = makeBtn(L10n::ui(QStringLiteral("全选")), L10n::ui(QStringLiteral("勾选当前列表里的全部书")));
    QPushButton *clearBtn = makeBtn(L10n::ui(QStringLiteral("清空")), L10n::ui(QStringLiteral("取消全部勾选")));
    connect(selectAllBtn, &QPushButton::clicked, this, &ShelfPage::selectAllBatch);
    connect(clearBtn, &QPushButton::clicked, this, &ShelfPage::clearBatchSelection);
    m_batchSelectButtons = { selectAllBtn, clearBtn };

    // 批量编辑（书架分组）：把勾选的书统一移到某个分组 / 加入收藏夹或手动分类。
    // 分组只有一个归属，弹窗里选「不分组」即移出；不再提供含义含糊的「追加式加入」。
    QPushButton *colBtn = makeBtn(L10n::ui(QStringLiteral("移到分组…")), L10n::ui(QStringLiteral("弹出纸白分组列表，把勾选的书移到所选分组；选「不分组」即移出分组")));
    connect(colBtn, &QPushButton::clicked, this, &ShelfPage::addSelectedToCollection);
    QPushButton *favBtn = makeBtn(L10n::ui(QStringLiteral("加入收藏夹…")), L10n::ui(QStringLiteral("把勾选的书加入同一个收藏夹")));
    connect(favBtn, &QPushButton::clicked, this, &ShelfPage::addSelectedToFavoriteFolder);
    QPushButton *catBtn = makeBtn(L10n::ui(QStringLiteral("加入分类…")), L10n::ui(QStringLiteral("把勾选的书加入同一个手动分类")));
    connect(catBtn, &QPushButton::clicked, this, &ShelfPage::addSelectedToCategory);
    m_batchEditButtons = { colBtn, favBtn, catBtn };

    // 分集管理：合并多本漫画为分集，或把一本多集漫画里的部分分集拆成独立书籍
    QPushButton *mergeBtn = makeBtn(L10n::ui(QStringLiteral("合并为分集")), L10n::ui(QStringLiteral("把勾选的漫画合并成一本多分集漫画")));
    connect(mergeBtn, &QPushButton::clicked, this, &ShelfPage::mergeSelectedEpisodes);
    QPushButton *splitBtn = makeBtn(L10n::ui(QStringLiteral("拆分分集")), L10n::ui(QStringLiteral("只勾一本多集漫画，把其中部分分集拆出为独立书籍")));
    connect(splitBtn, &QPushButton::clicked, this, &ShelfPage::splitSelectedEpisodes);
    m_episodeManageButtons = { mergeBtn, splitBtn };

    QPushButton *doneBtn = makeBtn(L10n::ui(QStringLiteral("完成")), L10n::ui(QStringLiteral("退出当前管理")));
    doneBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    connect(doneBtn, &QPushButton::clicked, this, [this] { setActionMode(false, false); });

    m_batchBar->hide();
    refreshBatchBar();
}

void ShelfPage::setActionMode(bool enabled, bool episodeMode)
{
    if (!enabled) {
        if (!m_batchMode)
            return;
        m_batchMode = false;
        m_episodeMode = false;
        m_batchSelected.clear();
    } else {
        if (m_batchMode && m_episodeMode == episodeMode)
            return;
        if (!m_batchMode || m_episodeMode != episodeMode)
            m_batchSelected.clear();
        m_batchMode = true;
        m_episodeMode = episodeMode;
    }
    if (m_batchBar)
        m_batchBar->setVisible(m_batchMode);
    refreshBatchBar();
    refreshCardsBatchState();
    emit batchModeChanged(m_batchMode);
}

void ShelfPage::setBatchMode(bool enabled)
{
    setActionMode(enabled, false);
}

void ShelfPage::setEpisodeManageMode(bool enabled)
{
    setActionMode(enabled, true);
}

void ShelfPage::toggleBatchSelection(qint64 bookId)
{
    if (!m_batchMode)
        return;
    if (bookId < 0) {
        // 分组堆叠卡：一次勾选 / 取消组内全部书
        if (!m_database || !m_database->isOpen())
            return;
        const QList<qint64> ids = OrganizationDao(*m_database).booksInCollection(-bookId);
        bool allSelected = !ids.isEmpty();
        for (qint64 id : ids)
            if (!m_batchSelected.contains(id))
                allSelected = false;
        for (qint64 id : ids) {
            if (allSelected)
                m_batchSelected.remove(id);
            else
                m_batchSelected.insert(id);
        }
        refreshBatchBar();
        refreshCardsBatchState();
        return;
    }
    if (m_batchSelected.contains(bookId))
        m_batchSelected.remove(bookId);
    else
        m_batchSelected.insert(bookId);
    refreshBatchBar();
    refreshCardsBatchState();
}

void ShelfPage::selectAllBatch()
{
    if (!m_batchMode)
        return;
    for (const ShelfEntry &entry : m_entries)
        m_batchSelected.insert(entry.summary.book.id);
    refreshBatchBar();
    refreshCardsBatchState();
}

void ShelfPage::clearBatchSelection()
{
    if (!m_batchMode)
        return;
    m_batchSelected.clear();
    refreshBatchBar();
    refreshCardsBatchState();
}

void ShelfPage::refreshBatchBar()
{
    if (!m_batchBar || !m_batchCountLabel)
        return;
    m_batchCountLabel->setText((m_episodeMode ? L10n::ui(QStringLiteral("分集管理 · 已选 %1 本"))
                                              : L10n::ui(QStringLiteral("批量编辑 · 已选 %1 本")))
                                   .arg(m_batchSelected.size()));
    if (m_batchHintLabel) {
        m_batchHintLabel->setText(m_episodeMode
                ? L10n::ui(QStringLiteral("勾选多本漫画可合并；只勾一本多集漫画可拆分"))
                : L10n::ui(QStringLiteral("先勾选要整理的书，再统一分组、收藏夹或分类")));
    }
    const bool hasSelection = !m_batchSelected.isEmpty();
    for (QPushButton *btn : m_batchEditButtons)
        btn->setVisible(!m_episodeMode);
    for (QPushButton *btn : m_episodeManageButtons)
        btn->setVisible(m_episodeMode);
    for (QPushButton *btn : m_batchEditButtons)
        btn->setEnabled(hasSelection);
    for (QPushButton *btn : m_episodeManageButtons)
        btn->setEnabled(hasSelection);
    for (QPushButton *btn : m_batchSelectButtons)
        btn->setEnabled(!m_entries.isEmpty());
}

void ShelfPage::refreshCardsBatchState()
{
    if (!m_cardsHost)
        return;
    const QList<BookCard *> cards = m_cardsHost->findChildren<BookCard *>();
    for (BookCard *card : cards) {
        card->setCheckable(m_batchMode);
        bool checked = false;
        if (m_batchMode && card->bookId() < 0 && m_database && m_database->isOpen()) {
            const QList<qint64> ids = OrganizationDao(*m_database).booksInCollection(-card->bookId());
            checked = !ids.isEmpty();
            for (qint64 id : ids)
                if (!m_batchSelected.contains(id))
                    checked = false;
        } else if (m_batchMode) {
            checked = m_batchSelected.contains(card->bookId());
        }
        card->setChecked(checked);
    }
}

const ShelfPage::ShelfEntry *ShelfPage::findEntry(qint64 bookId) const
{
    for (const ShelfEntry &e : m_entries) {
        if (e.summary.book.id == bookId)
            return &e;
    }
    return nullptr;
}

void ShelfPage::setViewMode(ViewMode mode)
{
    if (m_viewMode == mode)
        return;
    m_viewMode = mode;
    reload();
}

void ShelfPage::setTypeFilter(std::optional<BookType> type)
{
    // 漫画 / 小说分开放：没有“全部”，空值一律按漫画处理
    const BookType effective = type.value_or(BookType::Comic);
    if (m_typeFilter.has_value() && *m_typeFilter == effective)
        return;
    m_typeFilter = effective;
    for (int i = 0; i < m_filterChips.size(); ++i) {
        const BookType chipType = (i == 0) ? BookType::Comic : BookType::Novel;
        m_filterChips.at(i)->setChecked(chipType == effective);
    }
    reload();
}

void ShelfPage::setSortMode(ShelfQuery::Sort sort)
{
    if (m_sortMode == sort)
        return;
    m_sortMode = sort;
    reload();
}

void ShelfPage::setTagFilter(const QList<qint64> &tagIds, bool matchAll)
{
    m_tagFilter = tagIds;
    m_tagMatchAll = matchAll;
    reloadKeepingScroll();
}

void ShelfPage::toggleTagFilter(qint64 tagId)
{
    if (tagId <= 0)
        return;
    if (m_tagFilter.contains(tagId))
        m_tagFilter.removeAll(tagId);
    else
        m_tagFilter.append(tagId);
    reloadKeepingScroll();
}

void ShelfPage::clearTagFilter()
{
    if (m_tagFilter.isEmpty() && m_tagMatchAll)
        return;
    m_tagFilter.clear();
    m_tagMatchAll = true;
    reloadKeepingScroll();
}

void ShelfPage::setReadStateFilter(ShelfQuery::ReadState state)
{
    if (m_readState == state)
        return;
    m_readState = state;
    reloadKeepingScroll();
}

void ShelfPage::setCategoryFilter(qint64 categoryId)
{
    if (m_categoryFilter == categoryId)
        return;
    m_categoryFilter = categoryId;
    reloadKeepingScroll();
}

void ShelfPage::setFavoriteFolderFilter(qint64 folderId)
{
    if (m_favoriteFolderFilter == folderId)
        return;
    m_favoriteFolderFilter = folderId;
    reloadKeepingScroll();
}

void ShelfPage::setFavoriteOnlyFilter(bool only)
{
    if (m_favoriteOnly == only)
        return;
    m_favoriteOnly = only;
    reloadKeepingScroll();
}

void ShelfPage::setCollectionFilter(qint64 collectionId)
{
    if (m_collectionFilter == collectionId)
        return;
    m_collectionFilter = collectionId;
    reloadKeepingScroll();
}

void ShelfPage::setCollectionFilterInternal(qint64 collectionId)
{
    m_collectionFilter = collectionId;
    refreshSidebar();
    reloadKeepingScroll();
}

bool ShelfPage::hasExtraFilters() const
{
    return !m_tagFilter.isEmpty() || m_readState != ShelfQuery::ReadState::Any
        || m_categoryFilter > 0 || m_favoriteFolderFilter > 0 || m_collectionFilter > 0 || m_favoriteOnly
        || m_minFavoriteLevel > 0;
}

void ShelfPage::clearExtraFilters()
{
    if (!hasExtraFilters())
        return;
    m_tagFilter.clear();
    m_tagMatchAll = true;
    m_readState = ShelfQuery::ReadState::Any;
    m_categoryFilter = 0;
    m_favoriteFolderFilter = 0;
    m_collectionFilter = 0;
    m_favoriteOnly = false;
    m_minFavoriteLevel = 0;
    refreshSidebar();
    reloadKeepingScroll();
}

void ShelfPage::setSidebarCollapsed(bool collapsed)
{
    if (m_sidebarCollapsedFlag == collapsed)
        return;
    m_sidebarCollapsedFlag = collapsed;
    if (m_settings)
        m_settings->setShelfSidebarCollapsed(collapsed);
    applySidebarGeometry();
    refreshSidebar();
    emit contentChanged();
}

void ShelfPage::buildSidebarShell()
{
    auto *outer = new QVBoxLayout(m_sidebar);
    outer->setContentsMargins(8, 8, 8, 10);
    outer->setSpacing(4);

    // ---- 展开态：标题 + 收起按钮 + 动态内容 ----
    m_sidebarExpanded = new QWidget(m_sidebar);
    auto *el = new QVBoxLayout(m_sidebarExpanded);
    el->setContentsMargins(0, 0, 0, 0);
    el->setSpacing(4);

    auto *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(4);
    auto *title = new QLabel(L10n::ui(QStringLiteral("书架导航")), m_sidebarExpanded);
    Theme::setStyle(title, QStringLiteral(
        "color: #8c8578; font-size: 11px; font-weight: 600; background: transparent; padding-left: 4px;"));
    head->addWidget(title);
    head->addStretch(1);
    auto *collapseBtn = new QPushButton(QStringLiteral("‹"), m_sidebarExpanded);
    collapseBtn->setObjectName(QStringLiteral("ShelfNavAdd"));
    collapseBtn->setFixedSize(22, 22);
    collapseBtn->setCursor(Qt::PointingHandCursor);
    collapseBtn->setFocusPolicy(Qt::NoFocus);
    collapseBtn->setToolTip(L10n::ui(QStringLiteral("收起成竖条")));
    Theme::setStyle(collapseBtn, QStringLiteral(
        "QPushButton#ShelfNavAdd { border: 1px solid #e1dcd0; background: #fbfaf6; color: #6b6458;"
        " border-radius: 6px; font-size: 13px; padding: 0; }"
        "QPushButton#ShelfNavAdd:hover { background: #f0e4d5; border-color: #e0c9ae; color: #865127; }"));
    connect(collapseBtn, &QPushButton::clicked, this, [this] { setSidebarCollapsed(true); });
    head->addWidget(collapseBtn);
    el->addLayout(head);

    m_sidebarContentLayout = new QBoxLayout(QBoxLayout::TopToBottom, m_sidebarExpanded);
    m_sidebarContentLayout->setContentsMargins(0, 0, 0, 0);
    m_sidebarContentLayout->setSpacing(4);
    el->addLayout(m_sidebarContentLayout, 1);

    // ---- 收起态：窄竖条 ----
    m_sidebarCollapsed = new QWidget(m_sidebar);
    m_collapsedLayout = new QBoxLayout(QBoxLayout::TopToBottom, m_sidebarCollapsed);
    m_collapsedLayout->setContentsMargins(0, 0, 0, 0);
    m_collapsedLayout->setSpacing(4);

    outer->addWidget(m_sidebarExpanded, 1);
    outer->addWidget(m_sidebarCollapsed, 1);
}

void ShelfPage::applySidebarLayout()
{
    if (!m_bodyLayout || !m_sidebar || !m_cardsHost || !m_cardsScroll || !m_sidebarScroll)
        return;
    m_bodyLayout->removeWidget(m_sidebar);
    m_bodyLayout->removeWidget(m_cardsHost);
    m_bodyLayout->removeWidget(m_cardsScroll);
    m_bodyLayout->removeWidget(m_sidebarScroll);
    while (QLayoutItem *item = m_bodyLayout->takeAt(0))
        delete item;

    // 侧栏固定在右侧：卡片在左，侧栏在右；两列各自独立滚动
    m_bodyLayout->setDirection(QBoxLayout::LeftToRight);
    m_bodyLayout->addWidget(m_cardsScroll, 1);
    m_bodyLayout->addWidget(m_sidebarScroll, 0);
    applySidebarGeometry();
    m_bodyLayout->invalidate();
    if (QWidget *parent = m_bodyLayout->parentWidget())
        parent->updateGeometry();
    viewport()->update();
    m_cardsScroll->viewport()->update();
    m_sidebarScroll->viewport()->update();
}

void ShelfPage::applySidebarGeometry()
{
    if (!m_sidebar)
        return;
    const int w = m_sidebarCollapsedFlag ? kSidebarCollapsedWidth : kSidebarWidth;
    if (m_sidebarScroll) {
        m_sidebarScroll->setFixedWidth(w);
        m_sidebarScroll->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        m_sidebarScroll->updateGeometry();
    }
    m_sidebar->setMinimumHeight(0);
    m_sidebar->setMaximumHeight(QWIDGETSIZE_MAX);
    m_sidebar->setMinimumWidth(0);
    m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    m_sidebar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_sidebar->updateGeometry();
}
void ShelfPage::refreshCollapsedBar()
{
    if (!m_collapsedLayout || !m_sidebarCollapsed)
        return;

    std::function<void(QLayoutItem *)> clearItem = [&clearItem](QLayoutItem *item) {
        if (!item)
            return;
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        } else if (QLayout *child = item->layout()) {
            while (QLayoutItem *sub = child->takeAt(0))
                clearItem(sub);
        }
        delete item;
    };
    while (QLayoutItem *item = m_collapsedLayout->takeAt(0))
        clearItem(item);

    m_collapsedLayout->setDirection(QBoxLayout::TopToBottom);
    m_collapsedLayout->setSpacing(4);

    const QString compactStyle = QStringLiteral(
        "QPushButton#ShelfNavItem { border: none; background: transparent; color: #4a453b; font-size: 12px;"
        " text-align: center; padding: 0; border-radius: 7px; }"
        "QPushButton#ShelfNavItem:hover { background: rgba(28, 26, 21, 0.05); color: #1c1a15; }"
        "QPushButton#ShelfNavItem:checked { background: #f0e4d5; color: #865127; font-weight: 600; }");
    auto makeCompact = [this, &compactStyle](const QString &glyph, const QString &tip, bool checked,
                                             const std::function<void()> &onClick) {
        auto *btn = new QPushButton(glyph, m_sidebarCollapsed);
        btn->setObjectName(QStringLiteral("ShelfNavItem"));
        btn->setCheckable(true);
        btn->setChecked(checked);
        btn->setFixedSize(28, 28);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        Theme::setStyle(btn, compactStyle);
        connect(btn, &QPushButton::clicked, this, onClick);
        return btn;
    };

    auto *top = new QWidget(m_sidebarCollapsed);
    auto *topLay = new QVBoxLayout(top);
    topLay->setContentsMargins(0, 0, 0, 0);
    topLay->setSpacing(4);
    auto *expand = new QPushButton(QStringLiteral("›"), top);
    expand->setObjectName(QStringLiteral("ShelfNavAdd"));
    expand->setFixedSize(22, 22);
    expand->setCursor(Qt::PointingHandCursor);
    expand->setFocusPolicy(Qt::NoFocus);
    expand->setToolTip(L10n::ui(QStringLiteral("展开书架导航")));
    Theme::setStyle(expand, QStringLiteral(
        "QPushButton#ShelfNavAdd { border: 1px solid #e1dcd0; background: #fbfaf6; color: #6b6458;"
        " border-radius: 6px; font-size: 13px; padding: 0; }"
        "QPushButton#ShelfNavAdd:hover { background: #f0e4d5; border-color: #e0c9ae; color: #865127; }"));
    connect(expand, &QPushButton::clicked, this, [this] { setSidebarCollapsed(false); });
    topLay->addWidget(expand, 0, Qt::AlignHCenter);
    m_collapsedLayout->addWidget(top, 0, Qt::AlignHCenter);

    const bool noPlace = !m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0;
    m_collapsedLayout->addWidget(makeCompact(L10n::ui(QStringLiteral("默")), L10n::ui(QStringLiteral("默认浏览（清除收藏夹 / 分类 / 阅读状态筛选）")), noPlace && m_readState == ShelfQuery::ReadState::Any, [this] {
        m_favoriteOnly = false;
        m_favoriteFolderFilter = 0;
        m_categoryFilter = 0;
        m_readState = ShelfQuery::ReadState::Any;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(QStringLiteral("★"), L10n::ui(QStringLiteral("只看收藏")), m_favoriteOnly && noPlace, [this] {
        m_favoriteOnly = !(m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0);
        m_favoriteFolderFilter = 0;
        m_categoryFilter = 0;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(L10n::ui(QStringLiteral("未")), L10n::ui(QStringLiteral("未读")), m_readState == ShelfQuery::ReadState::Unread, [this] {
        m_readState = (m_readState == ShelfQuery::ReadState::Unread) ? ShelfQuery::ReadState::Any : ShelfQuery::ReadState::Unread;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(L10n::ui(QStringLiteral("读")), L10n::ui(QStringLiteral("在读")), m_readState == ShelfQuery::ReadState::Reading, [this] {
        m_readState = (m_readState == ShelfQuery::ReadState::Reading) ? ShelfQuery::ReadState::Any : ShelfQuery::ReadState::Reading;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addWidget(makeCompact(L10n::ui(QStringLiteral("完")), L10n::ui(QStringLiteral("已读完")), m_readState == ShelfQuery::ReadState::Finished, [this] {
        m_readState = (m_readState == ShelfQuery::ReadState::Finished) ? ShelfQuery::ReadState::Any : ShelfQuery::ReadState::Finished;
        reloadKeepingScroll();
    }));
    m_collapsedLayout->addStretch(1);
}

void ShelfPage::refreshSidebar()
{
    if (!m_sidebar || !m_sidebarContentLayout || !m_collapsedLayout || !m_sidebarExpanded || !m_sidebarCollapsed)
        return;

    m_sidebarExpanded->setVisible(!m_sidebarCollapsedFlag);
    m_sidebarCollapsed->setVisible(m_sidebarCollapsedFlag);
    if (m_sidebarCollapsedFlag) {
        refreshCollapsedBar();
        return;
    }

    std::function<void(QLayoutItem *)> clearItem = [&clearItem](QLayoutItem *item) {
        if (!item)
            return;
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        } else if (QLayout *child = item->layout()) {
            while (QLayoutItem *sub = child->takeAt(0))
                clearItem(sub);
        }
        delete item;
    };
    while (QLayoutItem *item = m_sidebarContentLayout->takeAt(0))
        clearItem(item);

    m_sidebarContentLayout->setDirection(QBoxLayout::TopToBottom);
    m_sidebarContentLayout->setSpacing(4);

    const QString itemStyle = QStringLiteral(
        "QPushButton#ShelfNavItem { border: none; background: transparent; color: #4a453b;"
        " font-size: 12px; text-align: left; padding: 0 10px; border-radius: 7px; }"
        "QPushButton#ShelfNavItem:hover { background: rgba(28, 26, 21, 0.05); color: #1c1a15; }"
        "QPushButton#ShelfNavItem:checked { background: #f0e4d5; color: #865127; font-weight: 600; }");
    auto makeItem = [&itemStyle](QWidget *parent, const QString &text, bool checked, const QString &tip) {
        auto *btn = new QPushButton(text, parent);
        btn->setObjectName(QStringLiteral("ShelfNavItem"));
        btn->setCheckable(true);
        btn->setChecked(checked);
        btn->setFixedHeight(28);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        Theme::setStyle(btn, itemStyle);
        return btn;
    };
    auto makeHLine = [this] {
        auto *line = new QFrame(m_sidebarExpanded);
        line->setObjectName(QStringLiteral("ShelfNavLine"));
        line->setFixedHeight(1);
        line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        Theme::setStyle(line, QStringLiteral("QFrame#ShelfNavLine { background: #ebe6da; border: none; }"));
        return line;
    };
    auto makeSection = [](QWidget *parent) {
        auto *sec = new QWidget(parent);
        auto *lay = new QVBoxLayout(sec);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(2);
        return qMakePair(sec, lay);
    };
    auto addHeader = [this](QWidget *parent, QVBoxLayout *lay, const QString &title,
                            const QString &addTip, const std::function<void()> &onAdd) {
        auto *host = new QWidget(parent);
        auto *row = new QHBoxLayout(host);
        row->setContentsMargins(4, 2, 2, 2);
        row->setSpacing(4);
        auto *label = new QLabel(title, host);
        Theme::setStyle(label, QStringLiteral(
            "color: #9a9284; font-size: 11px; font-weight: 600; background: transparent;"));
        row->addWidget(label);
        row->addStretch(1);
        if (onAdd) {
            auto *add = new QPushButton(QStringLiteral("＋"), host);
            add->setObjectName(QStringLiteral("ShelfNavAdd"));
            add->setFixedSize(22, 22);
            add->setCursor(Qt::PointingHandCursor);
            add->setFocusPolicy(Qt::NoFocus);
            add->setToolTip(addTip);
            Theme::setStyle(add, QStringLiteral(
                "QPushButton#ShelfNavAdd { border: 1px solid #e1dcd0; background: #fbfaf6;"
                " color: #6b6458; border-radius: 6px; font-size: 12px; padding: 0; }"
                "QPushButton#ShelfNavAdd:hover { background: #f0e4d5; border-color: #e0c9ae; color: #865127; }"));
            connect(add, &QPushButton::clicked, this, onAdd);
            row->addWidget(add);
        }
        lay->addWidget(host);
    };

    const bool dbOpen = m_database && m_database->isOpen();
    const bool noPlaceFilter = !m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0
            && m_collectionFilter == 0;

    // ---- 1. 浏览 ----
    auto quick = makeSection(m_sidebarExpanded);
    addHeader(quick.first, quick.second, L10n::ui(QStringLiteral("浏览")), QString(), nullptr);
    {
        auto *allBtn = makeItem(quick.first, L10n::ui(QStringLiteral("默认浏览")),
                                noPlaceFilter && m_readState == ShelfQuery::ReadState::Any,
                                L10n::ui(QStringLiteral("清除收藏夹 / 分类 / 阅读状态筛选（当前漫画 / 小说分栏不变）")));
        connect(allBtn, &QPushButton::clicked, this, [this] {
            m_favoriteOnly = false;
            m_favoriteFolderFilter = 0;
            m_categoryFilter = 0;
            m_collectionFilter = 0;
            m_readState = ShelfQuery::ReadState::Any;
            refreshSidebar();
            reloadKeepingScroll();
        });
        quick.second->addWidget(allBtn);

        auto *favAll = makeItem(quick.first, L10n::ui(QStringLiteral("★  只看收藏")), m_favoriteOnly && noPlaceFilter,
                                L10n::ui(QStringLiteral("评分 > 0 或已加入任意收藏夹的书")));
        connect(favAll, &QPushButton::clicked, this, [this] {
            m_favoriteOnly = !(m_favoriteOnly && m_favoriteFolderFilter == 0 && m_categoryFilter == 0);
            m_favoriteFolderFilter = 0;
            m_categoryFilter = 0;
            reloadKeepingScroll();
        });
        quick.second->addWidget(favAll);
    }

    // ---- 2. 阅读状态 ----
    auto stateSec = makeSection(m_sidebarExpanded);
    addHeader(stateSec.first, stateSec.second, L10n::ui(QStringLiteral("阅读状态")), QString(), nullptr);
    {
        struct StateDef { QString label; ShelfQuery::ReadState state; };
        const QList<StateDef> states = {
            { L10n::ui(QStringLiteral("未读")), ShelfQuery::ReadState::Unread },
            { L10n::ui(QStringLiteral("在读")), ShelfQuery::ReadState::Reading },
            { L10n::ui(QStringLiteral("已读完")), ShelfQuery::ReadState::Finished },
        };
        for (const StateDef &def : states) {
            QPushButton *btn = makeItem(stateSec.first, def.label, m_readState == def.state,
                                        L10n::ui(QStringLiteral("按阅读状态筛选（再点一次取消）")));
            connect(btn, &QPushButton::clicked, this, [this, state = def.state] {
                m_readState = (m_readState == state) ? ShelfQuery::ReadState::Any : state;
                reloadKeepingScroll();
            });
            stateSec.second->addWidget(btn);
        }
    }

    // ---- 2.5 动态分类：按收藏级别 / 书籍实际使用的标签自动归类（类型改由页头「漫画 / 小说」分栏） ----
    auto dynSec = makeSection(m_sidebarExpanded);
    addHeader(dynSec.first, dynSec.second, L10n::ui(QStringLiteral("动态分类")), QString(), nullptr);
    {
        struct FavDef { QString label; int level; };
        const QList<FavDef> favDefs = {
            { L10n::ui(QStringLiteral("★5 收藏")), 5 },
            { L10n::ui(QStringLiteral("★4 以上")), 4 },
            { L10n::ui(QStringLiteral("★3 以上")), 3 },
        };
        for (const FavDef &def : favDefs) {
            QPushButton *btn = makeItem(dynSec.first, def.label, m_minFavoriteLevel == def.level,
                                        L10n::ui(QStringLiteral("按收藏评分自动归类（再点一次取消）")));
            connect(btn, &QPushButton::clicked, this, [this, level = def.level] {
                m_minFavoriteLevel = (m_minFavoriteLevel == level) ? 0 : level;
                reloadKeepingScroll();
            });
            dynSec.second->addWidget(btn);
        }

        if (dbOpen) {
            QSqlQuery tq(m_database->db());
            if (tq.exec(QStringLiteral(
                    "SELECT t.id, t.name, COUNT(bt.book_id) AS c FROM tags t "
                    "JOIN book_tags bt ON bt.tag_id = t.id "
                    "GROUP BY t.id, t.name ORDER BY c DESC, t.name ASC LIMIT 4"))) {
                while (tq.next()) {
                    const qint64 tid = tq.value(0).toLongLong();
                    const QString name = tq.value(1).toString();
                    QPushButton *btn = makeItem(dynSec.first, L10n::ui(QStringLiteral("标签 · %1")).arg(name),
                                                m_tagFilter.contains(tid),
                                                L10n::ui(QStringLiteral("按标签筛选（可与其它标签组合 AND / OR）")));
                    connect(btn, &QPushButton::clicked, this, [this, tid] { toggleTagFilter(tid); });
                    dynSec.second->addWidget(btn);
                }
            }
        }
    }

    // 分组不放进侧栏：书架默认视图里同组多本书直接合并成一张堆叠卡片
    // ---- 3. 收藏夹 ----
    auto favSec = makeSection(m_sidebarExpanded);
    addHeader(favSec.first, favSec.second, L10n::ui(QStringLiteral("收藏夹")), L10n::ui(QStringLiteral("新建顶层收藏夹")), [this] {
        if (!m_database || !m_database->isOpen())
            return;
        bool ok = false;
        const QString name = promptText(this, L10n::ui(QStringLiteral("新建收藏夹")), L10n::ui(QStringLiteral("收藏夹名称：")), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        QString error;
        const qint64 id = OrganizationDao(*m_database).createFavoriteFolder(name.trimmed(), 0, 0, &error);
        if (id <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建收藏夹失败：%1")).arg(error));
            return;
        }
        emit messageRequested(L10n::ui(QStringLiteral("已新建收藏夹「%1」")).arg(name.trimmed()));
        refreshSidebar();
    });
    if (dbOpen) {
        OrganizationDao org(*m_database);
        const QList<FavoriteFolder> folders = org.listFavoriteFolders();
        if (folders.isEmpty()) {
            auto *hint = new QLabel(L10n::ui(QStringLiteral("还没有收藏夹，点右上角 ＋ 新建")), favSec.first);
            hint->setWordWrap(true);
            Theme::setStyle(hint, QStringLiteral(
                "color: #a39b8c; font-size: 11px; padding: 4px 6px; background: transparent;"));
            favSec.second->addWidget(hint);
        } else {
            std::function<void(qint64, int)> addFolderTree = [&](qint64 parentId, int depth) {
                for (const FavoriteFolder &f : folders) {
                    if (f.parentId != parentId)
                        continue;
                    QPushButton *btn = makeItem(favSec.first, QString(depth * 2, QChar(0x3000)) + f.name,
                                                m_favoriteFolderFilter == f.id,
                                                L10n::ui(QStringLiteral("左键筛选该收藏夹；右键可新建子收藏夹或删除")));
                    connect(btn, &QPushButton::clicked, this, [this, id = f.id] {
                        m_favoriteFolderFilter = (m_favoriteFolderFilter == id) ? 0 : id;
                        m_favoriteOnly = false;
                        m_categoryFilter = 0;
                        reloadKeepingScroll();
                    });
                    btn->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(btn, &QWidget::customContextMenuRequested, this, [this, f, btn](const QPoint &pos) {
                        if (!m_database || !m_database->isOpen())
                            return;
                        QMenu menu(this);
                        Theme::polishMenu(&menu);
                        QAction *newSub = menu.addAction(L10n::ui(QStringLiteral("新建子收藏夹…")));
                        QAction *del = menu.addAction(L10n::ui(QStringLiteral("删除收藏夹…")));
                        QAction *chosen = menu.exec(btn->mapToGlobal(pos));
                        OrganizationDao dao(*m_database);
                        if (chosen == newSub) {
                            bool ok = false;
                            const QString name = promptText(this, L10n::ui(QStringLiteral("新建子收藏夹")),
                                                            L10n::ui(QStringLiteral("在「%1」下新建子收藏夹：")).arg(f.name), &ok);
                            if (!ok || name.trimmed().isEmpty())
                                return;
                            QString error;
                            if (dao.createFavoriteFolder(name.trimmed(), f.id, 0, &error) <= 0) {
                                emit messageRequested(L10n::ui(QStringLiteral("新建子收藏夹失败：%1")).arg(error));
                                return;
                            }
                            emit messageRequested(L10n::ui(QStringLiteral("已新建子收藏夹「%1」")).arg(name.trimmed()));
                            refreshSidebar();
                        } else if (chosen == del) {
                            if (!confirmPaper(this, L10n::ui(QStringLiteral("删除收藏夹")),
                                              L10n::ui(QStringLiteral("要删除收藏夹「%1」吗？")).arg(f.name),
                                              L10n::ui(QStringLiteral("收藏夹里的书不会被删除，只是不再属于这个收藏夹；子收藏夹会一起删除。")),
                                              L10n::ui(QStringLiteral("删除"))))
                                return;
                            QString error;
                            if (!dao.deleteFavoriteFolder(f.id, &error)) {
                                emit messageRequested(L10n::ui(QStringLiteral("删除收藏夹失败：%1")).arg(error));
                                return;
                            }
                            if (m_favoriteFolderFilter == f.id)
                                m_favoriteFolderFilter = 0;
                            emit messageRequested(L10n::ui(QStringLiteral("已删除收藏夹「%1」")).arg(f.name));
                            reloadKeepingScroll();
                        }
                    });
                    favSec.second->addWidget(btn);
                    addFolderTree(f.id, depth + 1);
                }
            };
            addFolderTree(0, 0);
        }
    }

    // ---- 4. 手动分类 ----
    auto catSec = makeSection(m_sidebarExpanded);
    addHeader(catSec.first, catSec.second, L10n::ui(QStringLiteral("手动分类")), L10n::ui(QStringLiteral("新建顶层分类")), [this] {
        if (!m_database || !m_database->isOpen())
            return;
        bool ok = false;
        const QString name = promptText(this, L10n::ui(QStringLiteral("新建分类")), L10n::ui(QStringLiteral("分类名称：")), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        QString error;
        const qint64 id = OrganizationDao(*m_database).createCategory(name.trimmed(), 0, 0, &error);
        if (id <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建分类失败：%1")).arg(error));
            return;
        }
        emit messageRequested(L10n::ui(QStringLiteral("已新建分类「%1」")).arg(name.trimmed()));
        refreshSidebar();
    });
    if (dbOpen) {
        OrganizationDao org(*m_database);
        const QList<Category> cats = org.listCategories();
        if (cats.isEmpty()) {
            auto *hint = new QLabel(L10n::ui(QStringLiteral("还没有分类，点右上角 ＋ 新建")), catSec.first);
            hint->setWordWrap(true);
            Theme::setStyle(hint, QStringLiteral(
                "color: #a39b8c; font-size: 11px; padding: 4px 6px; background: transparent;"));
            catSec.second->addWidget(hint);
        } else {
            std::function<void(qint64, int)> addCatTree = [&](qint64 parentId, int depth) {
                for (const Category &c : cats) {
                    if (c.parentId != parentId)
                        continue;
                    QPushButton *btn = makeItem(catSec.first, QString(depth * 2, QChar(0x3000)) + c.name,
                                                m_categoryFilter == c.id,
                                                L10n::ui(QStringLiteral("左键筛选该分类；右键可新建子分类或删除")));
                    connect(btn, &QPushButton::clicked, this, [this, id = c.id] {
                        m_categoryFilter = (m_categoryFilter == id) ? 0 : id;
                        m_favoriteOnly = false;
                        m_favoriteFolderFilter = 0;
                        reloadKeepingScroll();
                    });
                    btn->setContextMenuPolicy(Qt::CustomContextMenu);
                    connect(btn, &QWidget::customContextMenuRequested, this, [this, c, btn](const QPoint &pos) {
                        if (!m_database || !m_database->isOpen())
                            return;
                        QMenu menu(this);
                        Theme::polishMenu(&menu);
                        QAction *newSub = menu.addAction(L10n::ui(QStringLiteral("新建子分类…")));
                        QAction *del = menu.addAction(L10n::ui(QStringLiteral("删除分类…")));
                        QAction *chosen = menu.exec(btn->mapToGlobal(pos));
                        OrganizationDao dao(*m_database);
                        if (chosen == newSub) {
                            bool ok = false;
                            const QString name = promptText(this, L10n::ui(QStringLiteral("新建子分类")),
                                                            L10n::ui(QStringLiteral("在「%1」下新建子分类：")).arg(c.name), &ok);
                            if (!ok || name.trimmed().isEmpty())
                                return;
                            QString error;
                            if (dao.createCategory(name.trimmed(), c.id, 0, &error) <= 0) {
                                emit messageRequested(L10n::ui(QStringLiteral("新建子分类失败：%1")).arg(error));
                                return;
                            }
                            emit messageRequested(L10n::ui(QStringLiteral("已新建子分类「%1」")).arg(name.trimmed()));
                            refreshSidebar();
                        } else if (chosen == del) {
                            if (!confirmPaper(this, L10n::ui(QStringLiteral("删除分类")),
                                              L10n::ui(QStringLiteral("要删除分类「%1」吗？")).arg(c.name),
                                              L10n::ui(QStringLiteral("分类里的书不会被删除，只是不再属于这个分类；子分类会一起删除。")),
                                              L10n::ui(QStringLiteral("删除"))))
                                return;
                            QString error;
                            if (!dao.deleteCategory(c.id, &error)) {
                                emit messageRequested(L10n::ui(QStringLiteral("删除分类失败：%1")).arg(error));
                                return;
                            }
                            if (m_categoryFilter == c.id)
                                m_categoryFilter = 0;
                            emit messageRequested(L10n::ui(QStringLiteral("已删除分类「%1」")).arg(c.name));
                            reloadKeepingScroll();
                        }
                    });
                    catSec.second->addWidget(btn);
                    addCatTree(c.id, depth + 1);
                }
            };
            addCatTree(0, 0);
        }
    }

    // ---- 组装（竖向） ----
    m_sidebarContentLayout->addWidget(quick.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(stateSec.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(dynSec.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(favSec.first);
    m_sidebarContentLayout->addWidget(makeHLine());
    m_sidebarContentLayout->addWidget(catSec.first);
    m_sidebarContentLayout->addStretch(1);
}

void ShelfPage::setSearchText(const QString &text)
{
    if (m_searchText == text)
        return;
    m_searchText = text;
    reload();
}

bool ShelfPage::addCurrentToReadingList()
{
    if (!m_database || !m_database->isOpen() || m_entries.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("当前书架没有可加入待读的书籍")));
        return false;
    }
    qint64 bookId = 0;
    if (auto *focused = qobject_cast<BookCard *>(QApplication::focusWidget())) {
        if (focused->bookId() < 0) {
            if (m_database && m_database->isOpen()) {
                const QList<qint64> ids = OrganizationDao(*m_database).booksInCollection(-focused->bookId());
                if (!ids.isEmpty())
                    bookId = ids.first();
            }
        } else if (findEntry(focused->bookId())) {
            bookId = focused->bookId();
        }
    }
    if (bookId <= 0)
        bookId = m_entries.first().summary.book.id;
    const ShelfEntry *entry = findEntry(bookId);
    const QString title = entry ? entry->summary.book.title : QString();
    ReadingDao reading(*m_database);
    if (reading.isInReadingList(bookId)) {
        emit messageRequested(L10n::ui(QStringLiteral("《%1》已经在待读清单里了")).arg(title));
        return true;
    }
    QString error;
    if (!reading.addToReadingList(bookId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("加入待读失败：%1")).arg(error));
        return false;
    }
    emit messageRequested(L10n::ui(QStringLiteral("已加入待读清单：《%1》")).arg(title));
    emit contentChanged();
    return true;
}

QList<ShelfPage::ShelfEntry> ShelfPage::queryEntries(QString *error) const
{
    QList<ShelfEntry> entries;
    if (!m_database || !m_database->isOpen()) {
        if (error)
            *error = L10n::ui(QStringLiteral("书库数据库未打开"));
        return entries;
    }

    ShelfQuery query;
    query.type = m_typeFilter;
    query.search = m_searchText;
    query.sort = m_sortMode;
    query.tagIds = m_tagFilter;
    query.tagMatchAll = m_tagMatchAll;
    query.readState = m_readState;
    query.categoryId = m_categoryFilter;
    query.favoriteFolderId = m_favoriteFolderFilter;
    query.collectionId = m_collectionFilter;
    query.favoriteOnly = m_favoriteOnly;
    query.minFavoriteLevel = m_minFavoriteLevel;
    // 进入某个分组卡片后显示组内书籍（由 query.collectionId 过滤），默认视图则由 buildItems 合成堆叠卡片
    const QList<BookSummary> list = BookDao(*m_database).list(query, error);
    if (error && !error->isEmpty())
        return entries;

    ChapterDao chapterDao(*m_database);
    FileDao fileDao(*m_database);
    for (const BookSummary &summary : list) {
        ShelfEntry e;
        e.summary = summary;
        const QList<Chapter> chapters = chapterDao.listByBook(summary.book.id);
        if (!chapters.isEmpty())
            e.pageCount = chapters.first().wordCount;
        const QList<BookFile> files = fileDao.listByBook(summary.book.id);
        if (!files.isEmpty()) {
            e.fileKind = files.first().kind;
            e.filePath = files.first().path;
            e.fileCount = files.size();
        }
        entries.append(e);
    }
    return entries;
}

QList<ShelfPage::ShelfItem> ShelfPage::buildItems(const QList<ShelfEntry> &entries) const
{
    QList<ShelfItem> items;
    if (m_collectionFilter > 0 || entries.isEmpty()) {
        for (const ShelfEntry &e : entries) {
            ShelfItem it;
            it.members.append(e);
            items.append(it);
        }
        return items;
    }
    // 默认视图：每本书取所属的第一个分组；同一分组 ≥2 本时合并为一个堆叠卡片，位置在该组第一本书出现处
    QHash<qint64, qint64> bookGroup;
    QHash<qint64, QString> groupNames;
    if (m_database && m_database->isOpen()) {
        QSqlQuery gq(m_database->db());
        if (gq.exec(QStringLiteral(
                "SELECT cb.book_id, c.id, c.name FROM collection_books cb "
                "JOIN collections c ON c.id = cb.collection_id ORDER BY c.id ASC, cb.rowid ASC"))) {
            while (gq.next()) {
                const qint64 bookId = gq.value(0).toLongLong();
                if (!bookGroup.contains(bookId)) {
                    const qint64 gid = gq.value(1).toLongLong();
                    bookGroup.insert(bookId, gid);
                    groupNames.insert(gid, gq.value(2).toString());
                }
            }
        }
    }
    QHash<qint64, int> groupCounts;
    for (const ShelfEntry &e : entries) {
        const qint64 gid = bookGroup.value(e.summary.book.id, 0);
        if (gid > 0)
            ++groupCounts[gid];
    }
    QHash<qint64, QList<ShelfEntry>> grouped;
    for (const ShelfEntry &e : entries) {
        const qint64 gid = bookGroup.value(e.summary.book.id, 0);
        if (gid > 0 && groupCounts.value(gid) > 1)
            grouped[gid].append(e);
    }
    QSet<qint64> emitted;
    for (const ShelfEntry &e : entries) {
        const qint64 gid = bookGroup.value(e.summary.book.id, 0);
        if (gid > 0 && groupCounts.value(gid) > 1) {
            if (emitted.contains(gid))
                continue;
            emitted.insert(gid);
            ShelfItem it;
            it.groupId = gid;
            it.groupName = groupNames.value(gid);
            it.members = grouped.value(gid);
            items.append(it);
        } else {
            ShelfItem it;
            it.members.append(e);
            items.append(it);
        }
    }
    return items;
}

QWidget *ShelfPage::makeCover(const ShelfEntry &entry, QWidget *parent, const QSize &size) const
{
    auto *cover = new CoverPlaceholder(entry.summary.book.title, parent);
    cover->setFixedSize(size);
    const QString coverPath = entry.summary.book.coverPath;
    if (!coverPath.isEmpty()) {
        const QPixmap pixmap = CoverCache::load(coverPath);
        if (!pixmap.isNull())
            cover->setCoverPixmap(pixmap);
    }
    makeMouseTransparent(cover);
    return cover;
}

void ShelfPage::reload()
{
    if (!m_cardsHost || !m_cardsLayout || !m_subLabel)
        return;

    refreshSidebar();

    // 先清掉旧卡片（hide + deleteLater，避免在旧卡片发出的信号里立刻析构导致悬空）
    while (QLayoutItem *item = m_cardsLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    m_entries.clear();
    m_items.clear();
    m_batchSelected.clear();
    refreshBatchBar();

    if (!m_database || !m_database->isOpen()) {
        m_subLabel->setText(L10n::ui(QStringLiteral("书库未打开")));
        m_cardsLayout->addWidget(buildEmptyState(0, true, L10n::ui(QStringLiteral("书库数据库未打开，无法读取书架")), m_cardsHost));
        emit contentChanged();
        return;
    }

    // 书库总数（不带筛选条件），用于页头分栏计数与副标题展示
    ShelfQuery allQuery;
    ShelfQuery comicQuery;
    comicQuery.type = BookType::Comic;
    ShelfQuery novelQuery;
    novelQuery.type = BookType::Novel;
    QString countError;
    const int total = BookDao(*m_database).count(allQuery, &countError);
    const int comics = countError.isEmpty() ? BookDao(*m_database).count(comicQuery, nullptr) : 0;
    const int novels = countError.isEmpty() ? BookDao(*m_database).count(novelQuery, nullptr)
                                            : qMax(0, total - comics);
    if (m_filterChips.size() >= 2) {
        m_filterChips.at(0)->setText(L10n::ui(QStringLiteral("漫画 %1")).arg(comics));
        m_filterChips.at(1)->setText(L10n::ui(QStringLiteral("小说 %1")).arg(novels));
    }
    if (total < 0) {
        m_subLabel->setText(L10n::ui(QStringLiteral("读取书库失败")));
        m_cardsLayout->addWidget(buildEmptyState(0, true, countError, m_cardsHost));
        emit contentChanged();
        return;
    }
    const bool novelTab = m_typeFilter.has_value() && *m_typeFilter == BookType::Novel;
    const QString tabName = novelTab ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"));
    const int tabCount = novelTab ? novels : comics;
    const bool inGroupView = m_collectionFilter > 0;
    m_groupBackBtn->setVisible(inGroupView);
    m_groupRenameBtn->setVisible(inGroupView);
    m_groupDissolveBtn->setVisible(inGroupView);
    if (inGroupView) {
        OrganizationDao org(*m_database);
        const std::optional<Collection> group = org.findCollection(m_collectionFilter);
        m_pageTitle->setText(group && !group->name.isEmpty() ? group->name : L10n::ui(QStringLiteral("分组")));
        m_subLabel->setText(L10n::ui(QStringLiteral("分组 · %1 本")).arg(org.booksInCollection(m_collectionFilter).size()));
    } else {
        m_pageTitle->setText(L10n::ui(QStringLiteral("书架")));
        m_subLabel->setText(L10n::ui(QStringLiteral("%1 · 共 %2 本%3"))
                            .arg(tabName).arg(tabCount)
                            .arg(hasExtraFilters() ? L10n::ui(QStringLiteral(" · 已筛选")) : QString()));
    }

    QString queryError;
    m_entries = queryEntries(&queryError);
    if (!queryError.isEmpty()) {
        m_cardsLayout->addWidget(buildEmptyState(total, true, queryError, m_cardsHost));
        emit contentChanged();
        return;
    }

    m_items = buildItems(m_entries);
    if (m_items.isEmpty()) {
        m_cardsLayout->addWidget(buildEmptyState(total, false, QString(), m_cardsHost));
        emit contentChanged();
        return;
    }

    QWidget *cards = m_viewMode == ViewMode::Grid ? buildGrid(m_items, m_cardsHost)
                                                  : buildList(m_items, m_cardsHost);
    m_cardsLayout->addWidget(cards);
    m_cardsLayout->activate();
    QTimer::singleShot(0, this, [this] { updateCoverHeights(); });
    viewport()->update();
    if (m_cardsScroll)
        m_cardsScroll->viewport()->update();
    emit contentChanged();
}

void ShelfPage::updateCoverHeights()
{
    if (m_viewMode != ViewMode::Grid || !m_cardsHost)
        return;
    const QList<CoverTile *> tiles = m_cardsHost->findChildren<CoverTile *>();
    if (tiles.isEmpty())
        return;
    QWidget *card = tiles.first()->parentWidget();
    QWidget *gridHost = card ? card->parentWidget() : nullptr;
    if (!gridHost || gridHost->width() <= 0)
        return;
    // 网格 4 列等宽；每张卡片左右各留 6px 内边距，封面格宽度 = 列宽 - 12
    constexpr int kCardPadX = 6;
    constexpr int kGridGap = 16;
    const int cols = qBound(2, m_gridColumns, 4);
    const int colW = (gridHost->width() - kGridGap * (cols - 1)) / cols;
    const int tileW = qMax(1, colW - kCardPadX * 2);
    const int tileH = qMax(1, qRound(tileW * kCoverHeightRatio));
    for (CoverTile *tile : tiles) {
        if (tile->minimumHeight() != tileH || tile->maximumHeight() != tileH)
            tile->setFixedHeight(tileH);
    }
}

int ShelfPage::gridColumnsForWidth(int width) const
{
    constexpr int kGap = 16;
    constexpr int kTargetColW = 220;
    if (width <= 0)
        return 4;
    // 四舍五入到最近列数，避免默认窗口宽度刚好卡在 3 / 4 列边界上被压成 3 列大封面
    return qBound(2, qRound(double(width + kGap) / double(kTargetColW + kGap)), 4);
}

void ShelfPage::relayoutGridForWidth()
{
    if (m_viewMode != ViewMode::Grid || !m_cardsHost)
        return;
    const int width = m_cardsHost->width();
    if (width <= 0)
        return;
    const int cols = gridColumnsForWidth(width);
    if (cols == m_gridColumns)
        return;
    m_gridColumns = cols;

    // 原地按新列数重排现有卡片（不重建 BookCard，避免整架闪一下）
    const QList<BookCard *> cards = m_cardsHost->findChildren<BookCard *>();
    QWidget *host = cards.isEmpty() ? nullptr : cards.first()->parentWidget();
    auto *grid = host ? qobject_cast<QGridLayout *>(host->layout()) : nullptr;
    if (grid) {
        QList<BookCard *> ordered;
        ordered.reserve(cards.size());
        while (QLayoutItem *item = grid->takeAt(0)) {
            if (QWidget *w = item->widget()) {
                if (auto *card = qobject_cast<BookCard *>(w))
                    ordered.append(card);
            }
            delete item;
        }
        for (int c = 0; c < 4; ++c)
            grid->setColumnStretch(c, 0);
        for (int c = 0; c < cols; ++c)
            grid->setColumnStretch(c, 1);
        for (int i = 0; i < ordered.size(); ++i)
            grid->addWidget(ordered.at(i), i / cols, i % cols);
    }
    updateCoverHeights();
    if (m_cardsHost)
        m_cardsHost->update();
}

bool ShelfPage::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_cardsHost && event->type() == QEvent::Resize) {
        QTimer::singleShot(0, this, [this] {
            relayoutGridForWidth();
            updateCoverHeights();
        });
    }
    return QScrollArea::eventFilter(watched, event);
}

void ShelfPage::showEvent(QShowEvent *event)
{
    QScrollArea::showEvent(event);
    // 从阅读页 / 简介页切回书架时，重新按当前列宽结算封面高度，避免布局沿用隐藏期间的旧尺寸
    QTimer::singleShot(0, this, [this] {
        relayoutGridForWidth();
        updateCoverHeights();
        if (m_cardsHost)
            m_cardsHost->update();
        viewport()->update();
    });
}

QWidget *ShelfPage::buildGroupHeader(qint64 groupId, QWidget *parent)
{
    auto *host = new QWidget(parent);
    host->setObjectName(QStringLiteral("PageCanvas"));
    host->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *row = new QHBoxLayout(host);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    auto *back = new QPushButton(L10n::ui(QStringLiteral("← 返回书架")), host);
    back->setObjectName(QStringLiteral("GhostBtn"));
    back->setCursor(Qt::PointingHandCursor);
    back->setFixedHeight(30);
    connect(back, &QPushButton::clicked, this, [this] { setCollectionFilterInternal(0); });
    row->addWidget(back);

    QString name;
    int count = 0;
    if (m_database && m_database->isOpen()) {
        OrganizationDao org(*m_database);
        const std::optional<Collection> found = org.findCollection(groupId);
        if (found)
            name = found->name;
        count = org.booksInCollection(groupId).size();
    }
    auto *title = new QLabel(name.isEmpty() ? L10n::ui(QStringLiteral("分组")) : name, host);
    title->setObjectName(QStringLiteral("CardTitle"));
    row->addSpacing(4);
    row->addWidget(title);
    auto *meta = new QLabel(L10n::ui(QStringLiteral("分组 · %1 本")).arg(count), host);
    meta->setObjectName(QStringLiteral("CardMeta"));
    row->addWidget(meta);
    row->addStretch(1);

    auto *renameBtn = new QPushButton(L10n::ui(QStringLiteral("重命名…")), host);
    renameBtn->setObjectName(QStringLiteral("GhostBtn"));
    renameBtn->setCursor(Qt::PointingHandCursor);
    renameBtn->setFixedHeight(30);
    connect(renameBtn, &QPushButton::clicked, this, [this, groupId] { editCollectionName(groupId); });
    row->addWidget(renameBtn);

    auto *dissolveBtn = new QPushButton(L10n::ui(QStringLiteral("解散分组…")), host);
    dissolveBtn->setObjectName(QStringLiteral("GhostBtn"));
    dissolveBtn->setCursor(Qt::PointingHandCursor);
    dissolveBtn->setFixedHeight(30);
    connect(dissolveBtn, &QPushButton::clicked, this, [this, groupId] { deleteCollectionWithConfirm(groupId); });
    row->addWidget(dissolveBtn);
    return host;
}

QWidget *ShelfPage::buildGrid(const QList<ShelfItem> &items, QWidget *parent)
{
    auto *host = new QWidget(parent);
    host->setObjectName(QStringLiteral("PageCanvas"));
    host->setAttribute(Qt::WA_StyledBackground, true);
    host->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto *grid = new QGridLayout(host);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(22);
    const int cols = qBound(2, m_gridColumns, 4);
    for (int c = 0; c < cols; ++c)
        grid->setColumnStretch(c, 1);

    for (int i = 0; i < items.size(); ++i) {
        const ShelfItem &item = items.at(i);
        if (item.isGroup()) {
            QStringList memberTitles;
            for (const ShelfEntry &m : item.members)
                memberTitles << m.summary.book.title;
            const QString groupTitle = item.groupName.isEmpty()
                    ? memberTitles.value(0) : item.groupName;
            auto *card = new BookCard(-item.groupId, host);
            card->setAccessibleName(L10n::ui(QStringLiteral("打开分组：%1")).arg(groupTitle));
            auto *cl = new QVBoxLayout(card);
            cl->setContentsMargins(6, 6, 6, 8);
            cl->setSpacing(8);
            cl->addWidget(new GroupCoverTile(item.members, card));

            auto *titleRow = new QHBoxLayout;
            titleRow->setSpacing(6);
            auto *title = new ElidedLabel(groupTitle, card);
            title->setObjectName(QStringLiteral("ShelfTitle"));
            title->setToolTip(groupTitle + QStringLiteral("\n") + memberTitles.join(QStringLiteral("\n")));
            makeMouseTransparent(title);
            titleRow->addWidget(title, 1);
            const Book &firstBook = item.members.first().summary.book;
            auto *badge = new QLabel(L10n::ui(QStringLiteral("%1 · %2 本"))
                                             .arg(typeText(firstBook.type)).arg(item.members.size()), card);
            badge->setObjectName(firstBook.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                                   : QStringLiteral("TypeBadgeMuted"));
            badge->setAlignment(Qt::AlignCenter);
            badge->setFixedHeight(20);
            badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            makeMouseTransparent(badge);
            titleRow->addWidget(badge, 0, Qt::AlignVCenter);
            cl->addLayout(titleRow);

            const QString metaText = memberTitles.join(QStringLiteral(" / "));
            auto *meta = new ElidedLabel(metaText, card);
            meta->setObjectName(QStringLiteral("CardMeta"));
            meta->setToolTip(memberTitles.join(QStringLiteral("\n")));
            meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            makeMouseTransparent(meta);
            cl->addWidget(meta);

            connect(card, &BookCard::activated, this, &ShelfPage::openInfo);
            connect(card, &BookCard::toggled, this, &ShelfPage::toggleBatchSelection);
            connect(card, &BookCard::menuRequested, this, &ShelfPage::showCardMenu);
            card->setDropEnabled(m_collectionFilter == 0);
            connect(card, &BookCard::cardDropped, this, [this, targetId = -item.groupId](qint64 sourceId) {
                handleCardDrop(sourceId, targetId);
            });
            if (m_batchMode) {
                card->setCheckable(true);
                bool allSelected = !item.members.isEmpty();
                for (const ShelfEntry &m : item.members)
                    if (!m_batchSelected.contains(m.summary.book.id))
                        allSelected = false;
                card->setChecked(allSelected);
            }
            grid->addWidget(card, i / cols, i % cols);
            continue;
        }
        const ShelfEntry &entry = item.members.first();
        const Book &book = entry.summary.book;

        auto *card = new BookCard(book.id, host);
        card->setAccessibleName(L10n::ui(QStringLiteral("打开简介：%1")).arg(book.title));
        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(6, 6, 6, 8);
        cl->setSpacing(8);

        cl->addWidget(makeCoverTile(entry, card));

        auto *titleRow = new QHBoxLayout;
        titleRow->setSpacing(6);
        auto *title = new ElidedLabel(book.title, card);
        title->setObjectName(QStringLiteral("ShelfTitle"));
        title->setToolTip(book.title);
        makeMouseTransparent(title);
        titleRow->addWidget(title, 1);

        if (book.sourceMismatch > 0) {
            const bool severe = book.sourceMismatch >= 2;
            auto *mismatchBadge = new QLabel(severe ? L10n::ui(QStringLiteral("书名不符")) : L10n::ui(QStringLiteral("元数据不符")), card);
            mismatchBadge->setObjectName(severe ? QStringLiteral("MismatchBadge")
                                                : QStringLiteral("MismatchBadgeMild"));
            mismatchBadge->setAlignment(Qt::AlignCenter);
            mismatchBadge->setFixedHeight(20);
            mismatchBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            mismatchBadge->setToolTip(severe
                    ? L10n::ui(QStringLiteral("文件名解析出的标题与书名对不上，标记不可忽略（仅作提醒，不影响阅读）；可在简介页重新检测或重新选择位置"))
                    : L10n::ui(QStringLiteral("页数 / 章节数或重复关联与记录不一致，可在简介页点「忽略标记」（仅作提醒，不影响阅读）")));
            makeMouseTransparent(mismatchBadge);
            titleRow->addWidget(mismatchBadge, 0, Qt::AlignVCenter);
        }

        auto *badge = new QLabel(typeText(book.type), card);
        badge->setObjectName(book.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                           : QStringLiteral("TypeBadgeMuted"));
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedHeight(20);
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        makeMouseTransparent(badge);
        titleRow->addWidget(badge, 0, Qt::AlignVCenter);
        cl->addLayout(titleRow);

        auto *meta = new QLabel(entryMetaText(entry), card);
        meta->setObjectName(QStringLiteral("CardMeta"));
        meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        makeMouseTransparent(meta);
        cl->addWidget(meta);

        connect(card, &BookCard::activated, this, &ShelfPage::openInfo);
        connect(card, &BookCard::toggled, this, &ShelfPage::toggleBatchSelection);
        connect(card, &BookCard::menuRequested, this, &ShelfPage::showCardMenu);
        card->setDropEnabled(m_collectionFilter == 0);
        connect(card, &BookCard::cardDropped, this, [this, targetId = book.id](qint64 sourceId) {
            handleCardDrop(sourceId, targetId);
        });
        if (m_batchMode) {
            card->setCheckable(true);
            card->setChecked(m_batchSelected.contains(book.id));
        }
        grid->addWidget(card, i / cols, i % cols);
    }
    return host;
}

QWidget *ShelfPage::buildList(const QList<ShelfItem> &items, QWidget *parent)
{
    auto *host = new QWidget(parent);
    host->setObjectName(QStringLiteral("PageCanvas"));
    host->setAttribute(Qt::WA_StyledBackground, true);
    host->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto *list = new QVBoxLayout(host);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(8);

    for (const ShelfItem &item : items) {
        if (item.isGroup()) {
            QStringList memberTitles;
            for (const ShelfEntry &m : item.members)
                memberTitles << m.summary.book.title;
            const QString groupTitle = item.groupName.isEmpty()
                    ? memberTitles.value(0) : item.groupName;
            auto *card = new BookCard(-item.groupId, host);
            card->setAccessibleName(L10n::ui(QStringLiteral("打开分组：%1")).arg(groupTitle));
            card->setFixedHeight(104);
            auto *row = new QHBoxLayout(card);
            row->setContentsMargins(12, 8, 16, 8);
            row->setSpacing(14);
            auto *gc = new GroupCoverTile(item.members, card);
            gc->setFixedSize(QSize(58, qRound(58 * kCoverHeightRatio)));
            row->addWidget(gc, 0, Qt::AlignVCenter);

            auto *col = new QVBoxLayout;
            col->setSpacing(6);
            col->addStretch(1);
            auto *title = new ElidedLabel(groupTitle, card);
            title->setObjectName(QStringLiteral("CardTitle"));
            title->setToolTip(groupTitle + QStringLiteral("\n") + memberTitles.join(QStringLiteral("\n")));
            makeMouseTransparent(title);
            col->addWidget(title);
            const QString metaText = memberTitles.join(QStringLiteral(" / "));
            auto *meta = new ElidedLabel(metaText, card);
            meta->setObjectName(QStringLiteral("CardMeta"));
            meta->setToolTip(memberTitles.join(QStringLiteral("\n")));
            meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            makeMouseTransparent(meta);
            col->addWidget(meta);
            col->addStretch(1);
            row->addLayout(col, 1);
            const Book &firstBook = item.members.first().summary.book;
            auto *badge = new QLabel(L10n::ui(QStringLiteral("%1 · %2 本"))
                                             .arg(typeText(firstBook.type)).arg(item.members.size()), card);
            badge->setObjectName(firstBook.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                                   : QStringLiteral("TypeBadgeMuted"));
            badge->setAlignment(Qt::AlignCenter);
            badge->setFixedHeight(20);
            badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            makeMouseTransparent(badge);
            row->addWidget(badge, 0, Qt::AlignVCenter);

            connect(card, &BookCard::activated, this, &ShelfPage::openInfo);
            connect(card, &BookCard::toggled, this, &ShelfPage::toggleBatchSelection);
            connect(card, &BookCard::menuRequested, this, &ShelfPage::showCardMenu);
            card->setDropEnabled(m_collectionFilter == 0);
            connect(card, &BookCard::cardDropped, this, [this, targetId = -item.groupId](qint64 sourceId) {
                handleCardDrop(sourceId, targetId);
            });
            if (m_batchMode) {
                card->setCheckable(true);
                bool allSelected = !item.members.isEmpty();
                for (const ShelfEntry &m : item.members)
                    if (!m_batchSelected.contains(m.summary.book.id))
                        allSelected = false;
                card->setChecked(allSelected);
            }
            list->addWidget(card);
            continue;
        }
        const ShelfEntry &entry = item.members.first();
        const Book &book = entry.summary.book;

        auto *card = new BookCard(book.id, host);
        card->setAccessibleName(L10n::ui(QStringLiteral("打开简介：%1")).arg(book.title));
        card->setFixedHeight(104);
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(12, 8, 16, 8);
        row->setSpacing(14);

        row->addWidget(makeCover(entry, card, QSize(58, qRound(58 * kCoverHeightRatio))), 0, Qt::AlignVCenter);

        auto *col = new QVBoxLayout;
        col->setSpacing(6);
        col->addStretch(1);
        auto *title = new ElidedLabel(book.title, card);
        title->setObjectName(QStringLiteral("CardTitle"));
        title->setToolTip(book.title);
        makeMouseTransparent(title);
        col->addWidget(title);

        auto *meta = new QLabel(entryMetaText(entry), card);
        meta->setObjectName(QStringLiteral("CardMeta"));
        makeMouseTransparent(meta);
        col->addWidget(meta);

        auto *path = new ElidedLabel(entry.filePath.isEmpty() ? L10n::ui(QStringLiteral("（文件记录缺失）"))
                                                              : QDir::toNativeSeparators(entry.filePath),
                                     card);
        path->setObjectName(QStringLiteral("RowMeta"));
        path->setToolTip(entry.filePath);
        makeMouseTransparent(path);
        col->addWidget(path);
        col->addStretch(1);
        row->addLayout(col, 1);

        if (book.sourceMismatch > 0) {
            const bool severe = book.sourceMismatch >= 2;
            auto *mismatchBadge = new QLabel(severe ? L10n::ui(QStringLiteral("书名不符")) : L10n::ui(QStringLiteral("元数据不符")), card);
            mismatchBadge->setObjectName(severe ? QStringLiteral("MismatchBadge")
                                                : QStringLiteral("MismatchBadgeMild"));
            mismatchBadge->setAlignment(Qt::AlignCenter);
            mismatchBadge->setFixedHeight(20);
            mismatchBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            mismatchBadge->setToolTip(severe
                    ? L10n::ui(QStringLiteral("文件名解析出的标题与书名对不上，标记不可忽略（仅作提醒，不影响阅读）；可在简介页重新检测或重新选择位置"))
                    : L10n::ui(QStringLiteral("页数 / 章节数或重复关联与记录不一致，可在简介页点「忽略标记」（仅作提醒，不影响阅读）")));
            makeMouseTransparent(mismatchBadge);
            row->addWidget(mismatchBadge, 0, Qt::AlignVCenter);
        }

        auto *badge = new QLabel(typeText(book.type), card);
        badge->setObjectName(book.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                           : QStringLiteral("TypeBadgeMuted"));
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedHeight(20);
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        makeMouseTransparent(badge);
        row->addWidget(badge, 0, Qt::AlignVCenter);

        connect(card, &BookCard::activated, this, &ShelfPage::openInfo);
        connect(card, &BookCard::toggled, this, &ShelfPage::toggleBatchSelection);
        connect(card, &BookCard::menuRequested, this, &ShelfPage::showCardMenu);
        card->setDropEnabled(m_collectionFilter == 0);
        connect(card, &BookCard::cardDropped, this, [this, targetId = book.id](qint64 sourceId) {
            handleCardDrop(sourceId, targetId);
        });
        if (m_batchMode) {
            card->setCheckable(true);
            card->setChecked(m_batchSelected.contains(book.id));
        }
        list->addWidget(card);
    }
    return host;
}

QWidget *ShelfPage::buildEmptyState(int totalBooks, bool failed, const QString &errorText, QWidget *parent)
{
    auto *card = new QFrame(parent);
    card->setObjectName(QStringLiteral("Card"));
    card->setMinimumHeight(250);
    auto *lay = new QVBoxLayout(card);
    lay->setContentsMargins(30, 30, 30, 30);
    lay->setSpacing(10);
    lay->addStretch(1);

    QString title;
    QString hint;
    if (failed) {
        title = L10n::ui(QStringLiteral("读取书库失败"));
        hint = errorText;
    } else if (totalBooks == 0) {
        title = L10n::ui(QStringLiteral("书架还是空的"));
        hint = L10n::ui(QStringLiteral("点击右上角「导入」，选择 ZIP / CBZ / RAR / CBR / 7Z 漫画包、TXT 小说或漫画文件夹，也可以直接拖进窗口"));
    } else {
        title = L10n::ui(QStringLiteral("没有找到符合条件的书"));
        hint = L10n::ui(QStringLiteral("换个搜索词，或者切换上方「漫画 / 小说」分栏、取消侧栏筛选试试"));
    }

    auto *titleLabel = new QLabel(title, card);
    titleLabel->setObjectName(QStringLiteral("CardTitle"));
    titleLabel->setAlignment(Qt::AlignCenter);
    lay->addWidget(titleLabel);

    auto *hintLabel = new QLabel(hint, card);
    hintLabel->setObjectName(QStringLiteral("SectionHint"));
    hintLabel->setAlignment(Qt::AlignCenter);
    hintLabel->setWordWrap(true);
    lay->addWidget(hintLabel);

    if (!failed && totalBooks == 0) {
        auto *importBtn = new QPushButton(L10n::ui(QStringLiteral("选择文件导入…")), card);
        importBtn->setObjectName(QStringLiteral("PrimaryBtn"));
        importBtn->setCursor(Qt::PointingHandCursor);
        importBtn->setFixedHeight(34);
        connect(importBtn, &QPushButton::clicked, this, &ShelfPage::importRequested);
        lay->addSpacing(6);
        lay->addWidget(importBtn, 0, Qt::AlignHCenter);
    }

    lay->addStretch(1);
    return card;
}

void ShelfPage::reloadKeepingScroll()
{
    const int pos = m_cardsScroll ? m_cardsScroll->verticalScrollBar()->value() : verticalScrollBar()->value();
    const int sidePos = m_sidebarScroll ? m_sidebarScroll->verticalScrollBar()->value() : 0;
    reload();
    // 等布局和滚动范围更新完，再把位置放回去（位置越界时 QScrollBar 会自动夹到最大值）
    QTimer::singleShot(0, this, [this, pos, sidePos] {
        if (m_cardsScroll)
            m_cardsScroll->verticalScrollBar()->setValue(pos);
        if (m_sidebarScroll)
            m_sidebarScroll->verticalScrollBar()->setValue(sidePos);
    });
}

void ShelfPage::openInfo(qint64 bookId)
{
    // 分组堆叠卡：点击进入分组视图；普通卡片开启简介页
    if (bookId < 0) {
        setCollectionFilterInternal(-bookId);
        return;
    }
    // 第 9 步起简介由 AppShell 切到 BookDetailPage“当前页”；ShelfPage 只负责发请求
    emit bookOpenRequested(bookId);
}

void ShelfPage::showCardMenu(qint64 bookId, const QPoint &globalPos)
{
    if (bookId < 0) {
        showGroupCardMenu(-bookId, globalPos);
        return;
    }
    const ShelfEntry *entry = findEntry(bookId);
    if (!entry || !m_database || !m_database->isOpen())
        return;
    const QString bookTitle = entry->summary.book.title;
    OrganizationDao org(*m_database);

    const bool inReadingList = ReadingDao(*m_database).isInReadingList(bookId);
    QMenu menu(this);
    Theme::polishMenu(&menu);
    QAction *infoAct = menu.addAction(L10n::ui(QStringLiteral("查看简介")));
    QAction *readAct = menu.addAction(L10n::ui(QStringLiteral("开始阅读")));
    QAction *groupAct = menu.addAction(L10n::ui(QStringLiteral("移到分组…")));
    QAction *leaveGroupAct = nullptr;
    if (m_collectionFilter > 0 && currentGroupOfBook(bookId) == m_collectionFilter) {
        const std::optional<Collection> cur = org.findCollection(m_collectionFilter);
        leaveGroupAct = menu.addAction(L10n::ui(QStringLiteral("移出分组「%1」")).arg(cur ? cur->name : QString()));
    }
    QAction *wantAct = menu.addAction(inReadingList ? L10n::ui(QStringLiteral("移出待读")) : L10n::ui(QStringLiteral("加入待读")));
    QAction *revealAct = menu.addAction(L10n::ui(QStringLiteral("在文件夹中显示")));
    menu.addSeparator();

    // 收藏夹：勾选状态 = 是否已在该收藏夹；支持顶层新建 / 子收藏夹嵌套
    const QList<FavoriteFolder> favorites = org.listFavoriteFolders();
    QMenu *favMenu = menu.addMenu(L10n::ui(QStringLiteral("收藏夹  ›")));
    Theme::polishMenu(favMenu);
    QHash<QAction *, qint64> folderActions;
    {
        std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
            for (const FavoriteFolder &f : favorites) {
                if (f.parentId != parentId)
                    continue;
                const bool inside = org.booksInFavoriteFolder(f.id).contains(bookId);
                QAction *act = favMenu->addAction(QString(depth * 2, QChar(0x3000))
                                                  + (inside ? QStringLiteral("✓ ") : QString()) + f.name);
                act->setData(f.id);
                folderActions.insert(act, f.id);
                addTree(f.id, depth + 1);
            }
        };
        addTree(0, 0);
    }
    if (!favorites.isEmpty())
        favMenu->addSeparator();
    QAction *newFavoriteAct = favMenu->addAction(L10n::ui(QStringLiteral("新建收藏夹…")));
    QAction *newSubFavoriteAct = favMenu->addAction(L10n::ui(QStringLiteral("新建子收藏夹…")));

    // 手动分类：同上，支持树形嵌套
    const QList<Category> categories = org.listCategories();
    QMenu *catMenu = menu.addMenu(L10n::ui(QStringLiteral("手动分类  ›")));
    Theme::polishMenu(catMenu);
    QHash<QAction *, qint64> categoryActions;
    {
        std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
            for (const Category &c : categories) {
                if (c.parentId != parentId)
                    continue;
                const bool inside = org.booksInCategory(c.id).contains(bookId);
                QAction *act = catMenu->addAction(QString(depth * 2, QChar(0x3000))
                                                  + (inside ? QStringLiteral("✓ ") : QString()) + c.name);
                act->setData(c.id);
                categoryActions.insert(act, c.id);
                addTree(c.id, depth + 1);
            }
        };
        addTree(0, 0);
    }
    if (!categories.isEmpty())
        catMenu->addSeparator();
    QAction *newCategoryAct = catMenu->addAction(L10n::ui(QStringLiteral("新建分类…")));
    QAction *newSubCategoryAct = catMenu->addAction(L10n::ui(QStringLiteral("新建子分类…")));

    // 分组：卡片右键只给一个清晰入口「移到分组…」，弹窗里单选分组 / 新建 / 不分组；不再使用嵌套菜单树
    menu.addSeparator();
    QAction *removeAct = menu.addAction(L10n::ui(QStringLiteral("从书库移除…")));

    QAction *chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (chosen == infoAct) {
        openInfo(bookId);
    } else if (chosen == readAct) {
        emit readRequested(bookId);
    } else if (chosen == groupAct) {
        const qint64 target = chooseGroupDialog({ bookId }, L10n::ui(QStringLiteral("移到分组")));
        if (target < 0)
            return;
        QString error;
        const qint64 before = currentGroupOfBook(bookId);
        if (target == before)
            return;
        if (!assignBooksToGroup({ bookId }, target, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("移到分组失败：%1")).arg(error));
            return;
        }
        if (target > 0) {
            const std::optional<Collection> c = org.findCollection(target);
            emit messageRequested(L10n::ui(QStringLiteral("已把《%1》移到分组「%2」"))
                                  .arg(bookTitle, c ? c->name : QString()));
        } else {
            emit messageRequested(L10n::ui(QStringLiteral("已把《%1》移出分组")).arg(bookTitle));
        }
        reloadKeepingScroll();
    } else if (chosen == wantAct) {
        ReadingDao reading(*m_database);
        QString error;
        const bool ok = inReadingList ? reading.removeFromReadingList(bookId, &error)
                                      : reading.addToReadingList(bookId, &error);
        if (!ok) {
            emit messageRequested(L10n::ui(QStringLiteral("%1失败：%2"))
                                  .arg(inReadingList ? L10n::ui(QStringLiteral("移出待读")) : L10n::ui(QStringLiteral("加入待读")), error));
            return;
        }
        emit messageRequested(inReadingList
                              ? L10n::ui(QStringLiteral("已移出待读清单：《%1》")).arg(bookTitle)
                              : L10n::ui(QStringLiteral("已加入待读清单：《%1》")).arg(bookTitle));
    } else if (chosen == leaveGroupAct) {
        QString error;
        if (!org.removeBookFromCollection(m_collectionFilter, bookId, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("移出分组失败：%1")).arg(error));
            return;
        }
        cleanupEmptyGroups();
        emit messageRequested(L10n::ui(QStringLiteral("已把《%1》移出当前分组")).arg(bookTitle));
        reloadKeepingScroll();
    } else if (chosen == revealAct) {
        revealInFolder(bookId);
    } else if (chosen == removeAct) {
        removeBookWithConfirm(bookId);
    } else if (folderActions.contains(chosen)) {
        const qint64 folderId = folderActions.value(chosen);
        const bool inside = org.booksInFavoriteFolder(folderId).contains(bookId);
        QString error;
        const bool ok = inside ? org.removeBookFromFavoriteFolder(folderId, bookId, &error)
                               : org.addBookToFavoriteFolder(folderId, bookId, &error);
        if (!ok) {
            emit messageRequested(L10n::ui(QStringLiteral("更新收藏夹失败：%1")).arg(error));
            return;
        }
        emit messageRequested(inside ? L10n::ui(QStringLiteral("已从收藏夹移出《%1》")).arg(bookTitle)
                                     : L10n::ui(QStringLiteral("已收藏《%1》")).arg(bookTitle));
        reloadKeepingScroll();
    } else if (chosen == newFavoriteAct || chosen == newSubFavoriteAct) {
        qint64 parentId = 0;
        if (chosen == newSubFavoriteAct) {
            if (favorites.isEmpty()) {
                emit messageRequested(L10n::ui(QStringLiteral("还没有收藏夹，先新建一个顶层收藏夹")));
                return;
            }
            QStringList names;
            for (const FavoriteFolder &f : favorites)
                names << f.name;
            const int idx = promptChoice(this, L10n::ui(QStringLiteral("新建子收藏夹")), L10n::ui(QStringLiteral("放到哪个收藏夹下面：")), names);
            if (idx < 0)
                return;
            parentId = favorites.at(idx).id;
        }
        bool ok = false;
        const QString name = promptText(this, L10n::ui(QStringLiteral("新建收藏夹")), L10n::ui(QStringLiteral("收藏夹名称：")), &ok);
        if (!ok || name.isEmpty())
            return;
        QString error;
        const qint64 newId = org.createFavoriteFolder(name, parentId, 0, &error);
        if (newId <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建收藏夹失败：%1")).arg(error));
            return;
        }
        if (!org.addBookToFavoriteFolder(newId, bookId, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("加入收藏夹失败：%1")).arg(error));
            return;
        }
        emit messageRequested(L10n::ui(QStringLiteral("已新建收藏夹「%1」并收藏《%2》")).arg(name, bookTitle));
        reloadKeepingScroll();
    } else if (categoryActions.contains(chosen)) {
        const qint64 catId = categoryActions.value(chosen);
        const bool inside = org.booksInCategory(catId).contains(bookId);
        QString error;
        const bool ok = inside ? org.removeBookFromCategory(catId, bookId, &error)
                               : org.addBookToCategory(catId, bookId, &error);
        if (!ok) {
            emit messageRequested(L10n::ui(QStringLiteral("更新分类失败：%1")).arg(error));
            return;
        }
        emit messageRequested(inside ? L10n::ui(QStringLiteral("已从分类移出《%1》")).arg(bookTitle)
                                     : L10n::ui(QStringLiteral("已把《%1》加入分类")).arg(bookTitle));
        reloadKeepingScroll();
    } else if (chosen == newCategoryAct || chosen == newSubCategoryAct) {
        qint64 parentId = 0;
        if (chosen == newSubCategoryAct) {
            if (categories.isEmpty()) {
                emit messageRequested(L10n::ui(QStringLiteral("还没有分类，先新建一个顶层分类")));
                return;
            }
            QStringList names;
            for (const Category &c : categories)
                names << c.name;
            const int idx = promptChoice(this, L10n::ui(QStringLiteral("新建子分类")), L10n::ui(QStringLiteral("放到哪个分类下面：")), names);
            if (idx < 0)
                return;
            parentId = categories.at(idx).id;
        }
        bool ok = false;
        const QString name = promptText(this, L10n::ui(QStringLiteral("新建分类")), L10n::ui(QStringLiteral("分类名称：")), &ok);
        if (!ok || name.isEmpty())
            return;
        QString error;
        const qint64 newId = org.createCategory(name, parentId, 0, &error);
        if (newId <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建分类失败：%1")).arg(error));
            return;
        }
        if (!org.addBookToCategory(newId, bookId, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("加入分类失败：%1")).arg(error));
            return;
        }
        emit messageRequested(L10n::ui(QStringLiteral("已新建分类「%1」并加入《%2》")).arg(name, bookTitle));
        reloadKeepingScroll();
    }
}

void ShelfPage::handleCardDrop(qint64 sourceId, qint64 targetId)
{
    if (!m_database || !m_database->isOpen() || sourceId == targetId)
        return;
    OrganizationDao org(*m_database);
    BookDao books(*m_database);
    auto titleOf = [&books](qint64 id) {
        const std::optional<Book> b = books.findById(id);
        return b ? b->title : QString();
    };
    QString error;

    if (targetId < 0) {
        const qint64 gid = -targetId;
        const std::optional<Collection> targetGroup = org.findCollection(gid);
        if (!targetGroup)
            return;
        if (sourceId > 0) {
            if (currentGroupOfBook(sourceId) == gid)
                return;
            if (!assignBooksToGroup({ sourceId }, gid, &error)) {
                emit messageRequested(L10n::ui(QStringLiteral("移到分组失败：%1")).arg(error));
                return;
            }
            emit messageRequested(L10n::ui(QStringLiteral("已把《%1》移到分组「%2」"))
                                  .arg(titleOf(sourceId), targetGroup->name));
            reloadKeepingScroll();
            return;
        }
        // 分组拖到分组上：合并到目标分组，源分组随后解散（书不会丢）
        const qint64 sgid = -sourceId;
        if (sgid == gid)
            return;
        const std::optional<Collection> sourceGroup = org.findCollection(sgid);
        if (!sourceGroup)
            return;
        const QList<qint64> moving = org.booksInCollection(sgid);
        assignBooksToGroup(moving, gid, &error);
        if (org.findCollection(sgid))
            org.deleteCollection(sgid, &error);
        emit messageRequested(L10n::ui(QStringLiteral("已把分组「%1」合并到「%2」"))
                              .arg(sourceGroup->name, targetGroup->name));
        reloadKeepingScroll();
        return;
    }

    if (sourceId < 0) {
        // 分组拖到单本书上：这本书被移入该分组（不再同时留在原分组）
        const qint64 gid = -sourceId;
        const std::optional<Collection> g = org.findCollection(gid);
        if (!g)
            return;
        if (currentGroupOfBook(targetId) == gid)
            return;
        if (!assignBooksToGroup({ targetId }, gid, &error)) {
            emit messageRequested(L10n::ui(QStringLiteral("移到分组失败：%1")).arg(error));
            return;
        }
        emit messageRequested(L10n::ui(QStringLiteral("已把《%1》移到分组「%2」"))
                              .arg(titleOf(targetId), g->name));
        reloadKeepingScroll();
        return;
    }

    // 两本单书拖到一起：新建分组收纳这两本；若已有同名分组则直接归入，避免出现重名分组
    bool ok = false;
    const QString name = PaperDialog::getText(this, L10n::ui(QStringLiteral("新建分组")),
                                              L10n::ui(QStringLiteral("分组名称：")), &ok,
                                              L10n::ui(QStringLiteral("新分组")));
    const QString trimmed = name.trimmed();
    if (!ok || trimmed.isEmpty())
        return;
    qint64 gid = 0;
    QString groupName = trimmed;
    for (const Collection &c : org.listCollections()) {
        if (c.name == trimmed) {
            gid = c.id;
            groupName = c.name;
            break;
        }
    }
    if (gid <= 0) {
        Collection c;
        c.name = trimmed;
        c.kind = CollectionKind::Unordered;
        c.parentId = 0;
        gid = org.createCollection(c, &error);
        if (gid <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建分组失败：%1")).arg(error));
            return;
        }
    }
    assignBooksToGroup({ sourceId, targetId }, gid, &error);
    emit messageRequested(L10n::ui(QStringLiteral("已把 2 本书移到分组「%1」")).arg(groupName));
    reloadKeepingScroll();
}

void ShelfPage::revealInFolder(qint64 bookId)
{
    if (!m_database || !m_database->isOpen())
        return;
    const QList<BookFile> files = FileDao(*m_database).listByBook(bookId);
    if (files.isEmpty())
        return;
    const QString path = QDir::cleanPath(files.first().path);
    if (!QFileInfo::exists(path)) {
        emit messageRequested(L10n::ui(QStringLiteral("文件不存在：%1")).arg(QDir::toNativeSeparators(path)));
        return;
    }
#ifdef Q_OS_WIN
    if (QFileInfo(path).isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else {
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                { QStringLiteral("/select,") + QDir::toNativeSeparators(path) });
    }
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath()));
#endif
}

void ShelfPage::convertVisibleTitles(bool toTraditional)
{
    QList<qint64> ids;
    ids.reserve(m_entries.size());
    for (const ShelfEntry &entry : m_entries)
        ids.append(entry.summary.book.id);
    convertBooks(ids, toTraditional);
}

void ShelfPage::toggleScriptConversion()
{
    // “按一下切换一下”：统计当前列表（标题 + 作者）转繁 / 转简分别会改动多少处，
    // 哪边改动多说明当前以另一侧为主，就直接切换过去；无需菜单、无需确认
    int tradChanges = 0;
    int simpChanges = 0;
    for (const ShelfEntry &entry : m_entries) {
        const Book &book = entry.summary.book;
        const QString combined = book.title + QLatin1Char('\n') + book.author;
        if (MetadataTools::toTraditional(combined) != combined)
            ++tradChanges;
        if (MetadataTools::toSimplified(combined) != combined)
            ++simpChanges;
    }
    bool toTraditional = true;
    if (tradChanges == 0 && simpChanges == 0) {
        emit messageRequested(L10n::ui(QStringLiteral("当前列表没有可转换的汉字")));
        return;
    }
    if (simpChanges > tradChanges)
        toTraditional = false;
    convertVisibleTitles(toTraditional);
}

void ShelfPage::mergeSelectedEpisodes()
{
    if (!m_database || !m_database->isOpen())
        return;
    if (m_batchSelected.size() < 2) {
        emit messageRequested(L10n::ui(QStringLiteral("至少勾选两本漫画才能合并为分集")));
        return;
    }
    BookDao bookDao(*m_database);
    QList<Book> books;
    for (qint64 id : m_batchSelected) {
        const std::optional<Book> found = bookDao.findById(id);
        if (found)
            books.append(*found);
    }
    for (const Book &b : books) {
        if (b.type != BookType::Comic) {
            emit messageRequested(L10n::ui(QStringLiteral("只有漫画可以合并为分集（《%1》不是漫画）")).arg(b.title));
            return;
        }
    }
    if (books.size() < 2) {
        emit messageRequested(L10n::ui(QStringLiteral("至少勾选两本漫画才能合并为分集")));
        return;
    }
    const QString mergedTitle = deriveMergedTitle(books);
    // 标题里有集号就按集号排（第 1 话 … 第 10 话）；没有集号信息时保留导入先后，合并后可在简介页用「上移 / 下移」调整
    int numberedCount = 0;
    for (const Book &b : books) {
        if (episodeNumberInTitle(b.title) > 0)
            ++numberedCount;
    }
    if (numberedCount == books.size()) {
        std::sort(books.begin(), books.end(), [](const Book &a, const Book &b) {
            const int na = episodeNumberInTitle(a.title);
            const int nb = episodeNumberInTitle(b.title);
            return na != nb ? na < nb : a.id < b.id;
        });
    } else {
        std::sort(books.begin(), books.end(), [](const Book &a, const Book &b) {
            return a.id < b.id;
        });
    }
    const Book target = books.first();
    const QList<BookFile> targetFiles = FileDao(*m_database).listByBook(target.id);
    const QList<Chapter> targetChapters = ChapterDao(*m_database).listByBook(target.id);

    QSqlDatabase db = m_database->db();
    if (!db.transaction()) {
        emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：%1")).arg(db.lastError().text()));
        return;
    }
    QSqlQuery q(db);
    int nextOrder = 0;
    for (const BookFile &f : targetFiles)
        nextOrder = qMax(nextOrder, f.sortOrder + 1);
    int nextIndex = targetChapters.size();
    // 主书籍只有一集时把“全一话”改成书名，并把这本书自己的简介 / 作者等元数据记到这一集上，
    // 以后拆出时才能恢复
    if (targetChapters.size() == 1) {
        const Chapter &tc = targetChapters.first();
        const QString tcTitle = (tc.title.trimmed().isEmpty()
                                 || tc.title.trimmed() == QStringLiteral("全一话"))
                ? (target.title.trimmed().isEmpty() ? QStringLiteral("第 1 集") : target.title.trimmed())
                : tc.title.trimmed();
        q.prepare(QStringLiteral(
            "UPDATE chapters SET title = ?, description = ?, author = ?, original_title = ?, published_on = ? WHERE id = ?"));
        q.addBindValue(tcTitle);
        q.addBindValue(target.description);
        q.addBindValue(target.author);
        q.addBindValue(target.originalTitle);
        q.addBindValue(target.publishedOn);
        q.addBindValue(tc.id);
        if (!q.exec()) {
            db.rollback();
            emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：%1")).arg(q.lastError().text()));
            return;
        }
    }
    int addedEpisodes = 0;
    QStringList coverFilesToDelete;
    const QString coversDir = QDir(m_libraryRoot).filePath(QStringLiteral("covers"));
    for (int bi = 1; bi < books.size(); ++bi) {
        const Book &src = books.at(bi);
        const QList<BookFile> srcFiles = FileDao(*m_database).listByBook(src.id);
        const QList<Chapter> srcChapters = ChapterDao(*m_database).listByBook(src.id);
        if (srcFiles.isEmpty())
            continue;
        // 记录需要清理的封面文件（书库 covers/ 下）
        if (!src.coverPath.isEmpty() && QDir::cleanPath(src.coverPath).startsWith(QDir::cleanPath(coversDir) + QLatin1Char('/')))
            coverFilesToDelete << src.coverPath;
        for (const BookCover &c : CoverDao(*m_database).listByBook(src.id)) {
            if (!c.path.isEmpty() && QDir::cleanPath(c.path).startsWith(QDir::cleanPath(coversDir) + QLatin1Char('/')))
                coverFilesToDelete << c.path;
        }
        for (const BookFile &f : srcFiles) {
            q.prepare(QStringLiteral("UPDATE book_files SET book_id = ?, sort_order = ? WHERE id = ? AND book_id = ?"));
            q.addBindValue(target.id);
            q.addBindValue(nextOrder++);
            q.addBindValue(f.id);
            q.addBindValue(src.id);
            if (!q.exec() || q.numRowsAffected() != 1) {
                db.rollback();
                emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：无法转移文件记录")));
                return;
            }
        }
        if (srcChapters.isEmpty()) {
            Chapter c;
            c.bookId = target.id;
            c.fileId = srcFiles.first().id;
            c.indexNo = ++nextIndex;
            c.title = src.title;
            c.wordCount = 0;
            c.description = src.description;
            c.author = src.author;
            c.originalTitle = src.originalTitle;
            c.publishedOn = src.publishedOn;
            QString cerr;
            if (ChapterDao(*m_database).add(c, &cerr) <= 0) {
                db.rollback();
                emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：%1")).arg(cerr));
                return;
            }
        } else if (srcChapters.size() == 1) {
            // 单集书籍被合并成别人的一集：把这本书自己的标题 / 简介 / 作者等原样存到这一集上
            const Chapter &c = srcChapters.first();
            QString title = c.title.trimmed();
            if (title.isEmpty() || title == QStringLiteral("全一话"))
                title = src.title.trimmed().isEmpty() ? QStringLiteral("分集") : src.title.trimmed();
            q.prepare(QStringLiteral(
                "UPDATE chapters SET book_id = ?, index_no = ?, title = ?, description = ?, author = ?, original_title = ?, published_on = ? "
                "WHERE id = ? AND book_id = ?"));
            q.addBindValue(target.id);
            q.addBindValue(++nextIndex);
            q.addBindValue(title);
            q.addBindValue(src.description);
            q.addBindValue(src.author);
            q.addBindValue(src.originalTitle);
            q.addBindValue(src.publishedOn);
            q.addBindValue(c.id);
            q.addBindValue(src.id);
            if (!q.exec()) {
                db.rollback();
                emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：无法转移章节记录")));
                return;
            }
        } else {
            for (const Chapter &c : srcChapters) {
                QString title = c.title.trimmed();
                if (title.isEmpty() || title == QStringLiteral("全一话"))
                    title = src.title.trimmed().isEmpty() ? QStringLiteral("分集") : src.title.trimmed();
                q.prepare(QStringLiteral("UPDATE chapters SET book_id = ?, index_no = ?, title = ? WHERE id = ? AND book_id = ?"));
                q.addBindValue(target.id);
                q.addBindValue(++nextIndex);
                q.addBindValue(title);
                q.addBindValue(c.id);
                q.addBindValue(src.id);
                if (!q.exec()) {
                    db.rollback();
                    emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：无法转移章节记录")));
                    return;
                }
            }
        }
        ++addedEpisodes;
        q.prepare(QStringLiteral("DELETE FROM books WHERE id = ?"));
        q.addBindValue(src.id);
        if (!q.exec()) {
            db.rollback();
            emit messageRequested(L10n::ui(QStringLiteral("合并分集失败：%1")).arg(q.lastError().text()));
            return;
        }
    }
    // 合并各分集的简介（去重、保持分集顺序），避免合并后只剩第一话的简介
    QStringList descriptions;
    for (const Book &b : books) {
        const QString d = b.description.trimmed();
        if (!d.isEmpty() && !descriptions.contains(d))
            descriptions << d;
    }
    QString mergedDescription = descriptions.isEmpty() ? target.description : descriptions.join(QStringLiteral("\n\n"));
    if (mergedDescription.isNull())
        mergedDescription = QStringLiteral("");
    q.prepare(QStringLiteral("UPDATE books SET title = ?, description = ?, updated_at = ? WHERE id = ?"));
    q.addBindValue(mergedTitle);
    q.addBindValue(mergedDescription);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(target.id);
    if (!q.exec()) {
        db.rollback();
        emit messageRequested(L10n::ui(QStringLiteral("保存合并结果失败：%1")).arg(q.lastError().text()));
        return;
    }
    if (!db.commit()) {
        db.rollback();
        emit messageRequested(L10n::ui(QStringLiteral("保存合并结果失败：%1")).arg(db.lastError().text()));
        return;
    }
    for (const QString &path : coverFilesToDelete) {
        if (QFileInfo::exists(path))
            QFile::remove(path);
    }
    if (addedEpisodes <= 0) {
        emit messageRequested(L10n::ui(QStringLiteral("勾选的漫画没有可合并的文件")));
        return;
    }
    setBatchMode(false);
    reload();
    emit messageRequested(L10n::ui(QStringLiteral("已合并为《%1》的分集（共 %2 集），可在简介页改名或调整顺序"))
                              .arg(mergedTitle).arg(FileDao(*m_database).listByBook(target.id).size()));
}

void ShelfPage::addSelectedToFavoriteFolder()
{
    if (!m_database || !m_database->isOpen())
        return;
    if (m_batchSelected.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("先点卡片勾选要分组的书")));
        return;
    }
    OrganizationDao org(*m_database);
    const QList<FavoriteFolder> folders = org.listFavoriteFolders();
    QMenu menu(this);
    Theme::polishMenu(&menu);
    QHash<QAction *, qint64> folderActions;
    std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
        for (const FavoriteFolder &f : folders) {
            if (f.parentId != parentId)
                continue;
            QAction *act = menu.addAction(QString(depth * 2, QChar(0x3000)) + f.name);
            folderActions.insert(act, f.id);
            addTree(f.id, depth + 1);
        }
    };
    addTree(0, 0);
    if (!folders.isEmpty())
        menu.addSeparator();
    QAction *newAct = menu.addAction(L10n::ui(QStringLiteral("新建收藏夹…")));
    QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen)
        return;

    qint64 folderId = 0;
    QString folderName;
    QString error;
    if (chosen == newAct) {
        bool ok = false;
        const QString name = promptText(this, L10n::ui(QStringLiteral("新建收藏夹")), L10n::ui(QStringLiteral("收藏夹名称：")), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        folderId = org.createFavoriteFolder(name.trimmed(), 0, 0, &error);
        if (folderId <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建收藏夹失败：%1")).arg(error));
            return;
        }
        folderName = name.trimmed();
    } else {
        folderId = folderActions.value(chosen);
        for (const FavoriteFolder &f : folders) {
            if (f.id == folderId) {
                folderName = f.name;
                break;
            }
        }
    }
    if (folderId <= 0)
        return;
    int added = 0;
    for (qint64 bookId : m_batchSelected) {
        if (org.addBookToFavoriteFolder(folderId, bookId, &error))
            ++added;
    }
    emit messageRequested(L10n::ui(QStringLiteral("已把 %1 本加入收藏夹「%2」")).arg(added).arg(folderName));
    reloadKeepingScroll();
}

void ShelfPage::addSelectedToCategory()
{
    if (!m_database || !m_database->isOpen())
        return;
    if (m_batchSelected.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("先点卡片勾选要分组的书")));
        return;
    }
    OrganizationDao org(*m_database);
    const QList<Category> categories = org.listCategories();
    QMenu menu(this);
    Theme::polishMenu(&menu);
    QHash<QAction *, qint64> categoryActions;
    std::function<void(qint64, int)> addTree = [&](qint64 parentId, int depth) {
        for (const Category &c : categories) {
            if (c.parentId != parentId)
                continue;
            QAction *act = menu.addAction(QString(depth * 2, QChar(0x3000)) + c.name);
            categoryActions.insert(act, c.id);
            addTree(c.id, depth + 1);
        }
    };
    addTree(0, 0);
    if (!categories.isEmpty())
        menu.addSeparator();
    QAction *newAct = menu.addAction(L10n::ui(QStringLiteral("新建分类…")));
    QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen)
        return;

    qint64 categoryId = 0;
    QString categoryName;
    QString error;
    if (chosen == newAct) {
        bool ok = false;
        const QString name = promptText(this, L10n::ui(QStringLiteral("新建分类")), L10n::ui(QStringLiteral("分类名称：")), &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        categoryId = org.createCategory(name.trimmed(), 0, 0, &error);
        if (categoryId <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建分类失败：%1")).arg(error));
            return;
        }
        categoryName = name.trimmed();
    } else {
        categoryId = categoryActions.value(chosen);
        for (const Category &c : categories) {
            if (c.id == categoryId) {
                categoryName = c.name;
                break;
            }
        }
    }
    if (categoryId <= 0)
        return;
    int added = 0;
    for (qint64 bookId : m_batchSelected) {
        if (org.addBookToCategory(categoryId, bookId, &error))
            ++added;
    }
    emit messageRequested(L10n::ui(QStringLiteral("已把 %1 本加入分类「%2」")).arg(added).arg(categoryName));
    reloadKeepingScroll();
}

void ShelfPage::editCollectionName(qint64 collectionId)
{
    if (!m_database || !m_database->isOpen())
        return;
    OrganizationDao org(*m_database);
    const std::optional<Collection> found = org.findCollection(collectionId);
    if (!found)
        return;
    bool ok = false;
    const QString name = PaperDialog::getText(this, L10n::ui(QStringLiteral("重命名分组")),
                                              L10n::ui(QStringLiteral("分组名称：")), &ok, found->name);
    if (!ok || name.trimmed().isEmpty() || name.trimmed() == found->name)
        return;
    Collection updated = *found;
    updated.name = name.trimmed();
    QString error;
    if (!org.updateCollection(updated, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("重命名分组失败：%1")).arg(error));
        return;
    }
    emit messageRequested(L10n::ui(QStringLiteral("分组已重命名为「%1」")).arg(updated.name));
    reloadKeepingScroll();
}

void ShelfPage::deleteCollectionWithConfirm(qint64 collectionId)
{
    if (!m_database || !m_database->isOpen())
        return;
    OrganizationDao org(*m_database);
    const std::optional<Collection> found = org.findCollection(collectionId);
    if (!found)
        return;
    if (!confirmPaper(this, L10n::ui(QStringLiteral("解散分组")),
                      L10n::ui(QStringLiteral("解散分组「%1」？")).arg(found->name),
                      L10n::ui(QStringLiteral("只解散分组，不会删除书；组里的书会回到普通书架。")),
                      L10n::ui(QStringLiteral("解散"))))
        return;
    QString error;
    if (!org.deleteCollection(collectionId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("解散分组失败：%1")).arg(error));
        return;
    }
    if (m_collectionFilter == collectionId)
        m_collectionFilter = 0;
    emit messageRequested(L10n::ui(QStringLiteral("已解散分组「%1」")).arg(found->name));
    reloadKeepingScroll();
}

void ShelfPage::showGroupCardMenu(qint64 collectionId, const QPoint &globalPos)
{
    if (!m_database || !m_database->isOpen())
        return;
    OrganizationDao org(*m_database);
    const std::optional<Collection> found = org.findCollection(collectionId);
    if (!found)
        return;
    QMenu menu(this);
    Theme::polishMenu(&menu);
    QAction *openAct = menu.addAction(L10n::ui(QStringLiteral("打开分组")));
    QAction *renameAct = menu.addAction(L10n::ui(QStringLiteral("重命名分组…")));
    menu.addSeparator();
    QAction *deleteAct = menu.addAction(L10n::ui(QStringLiteral("解散分组…")));
    QAction *chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (chosen == openAct)
        setCollectionFilterInternal(collectionId);
    else if (chosen == renameAct)
        editCollectionName(collectionId);
    else if (chosen == deleteAct)
        deleteCollectionWithConfirm(collectionId);
}

void ShelfPage::addBooksToCollection(qint64 collectionId, const QList<qint64> &bookIds)
{
    if (!m_database || !m_database->isOpen() || collectionId <= 0 || bookIds.isEmpty())
        return;
    OrganizationDao org(*m_database);
    int nextOrder = org.booksInCollection(collectionId).size();
    QString error;
    int added = 0;
    for (qint64 bookId : bookIds) {
        if (org.addBookToCollection(collectionId, bookId, nextOrder, QString(), &error)) {
            ++nextOrder;
            ++added;
        }
    }
    if (m_collectionFilter == collectionId) {
        refreshSidebar();
        reloadKeepingScroll();
    } else {
        refreshSidebar();
    }
    if (added > 0)
        emit messageRequested(L10n::ui(QStringLiteral("已把 %1 本书加入分组")).arg(added));
}

qint64 ShelfPage::currentGroupOfBook(qint64 bookId) const
{
    if (!m_database || !m_database->isOpen() || bookId <= 0)
        return 0;
    OrganizationDao org(*m_database);
    const QList<Collection> collections = org.listCollections();
    for (const Collection &c : collections) {
        if (c.id > 0 && org.booksInCollection(c.id).contains(bookId))
            return c.id;
    }
    return 0;
}

void ShelfPage::cleanupEmptyGroups()
{
    if (!m_database || !m_database->isOpen())
        return;
    OrganizationDao org(*m_database);
    const QList<Collection> collections = org.listCollections();
    for (const Collection &c : collections) {
        if (c.id > 0 && org.booksInCollection(c.id).isEmpty())
            org.deleteCollection(c.id);
    }
}

bool ShelfPage::assignBooksToGroup(const QList<qint64> &bookIds, qint64 groupId, QString *error)
{
    if (!m_database || !m_database->isOpen())
        return false;
    OrganizationDao org(*m_database);
    bool allOk = true;
    for (qint64 bookId : bookIds) {
        if (bookId <= 0)
            continue;
        if (!org.setBookCollection(bookId, groupId, error))
            allOk = false;
    }
    cleanupEmptyGroups();
    return allOk;
}

qint64 ShelfPage::chooseGroupDialog(const QList<qint64> &bookIds, const QString &title)
{
    if (!m_database || !m_database->isOpen() || bookIds.isEmpty())
        return -1;
    OrganizationDao org(*m_database);
    QList<Collection> collections = org.listCollections();
    std::sort(collections.begin(), collections.end(), [](const Collection &a, const Collection &b) {
        const int cmp = QString::localeAwareCompare(a.name, b.name);
        return cmp != 0 ? cmp < 0 : a.id < b.id;
    });

    // 选中集合当前共同的归属（全部在同一分组 / 全部未分组）时预先勾选；混合归属则不预选，用户必须明确选一个
    const qint64 firstGroup = currentGroupOfBook(bookIds.first());
    bool sameGroup = true;
    for (qint64 id : bookIds) {
        if (currentGroupOfBook(id) != firstGroup) {
            sameGroup = false;
            break;
        }
    }
    std::optional<qint64> chosen;
    if (sameGroup)
        chosen = firstGroup;

    PaperDialog dialog(this, title);
    dialog.setFixedWidth(384);

    QString headingText;
    if (bookIds.size() == 1) {
        const std::optional<Book> found = BookDao(*m_database).findById(bookIds.first());
        headingText = L10n::ui(QStringLiteral("把《%1》移到：")).arg(found ? found->title : QString());
    } else {
        headingText = L10n::ui(QStringLiteral("把选中的 %1 本书移到：")).arg(bookIds.size());
    }
    auto *heading = new QLabel(headingText, &dialog);
    heading->setObjectName(QStringLiteral("DialogHeading"));
    heading->setWordWrap(true);
    dialog.bodyLayout()->addWidget(heading);

    auto *scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
            "QScrollArea { background: transparent; }"
            "QScrollArea > QWidget > QWidget { background: transparent; }"));
    const int rowCount = collections.size() + 1;
    scroll->setFixedHeight(qMin(296, rowCount * 40 + 8));
    dialog.bodyLayout()->addWidget(scroll);

    auto *list = new QWidget(scroll);
    auto *listLayout = new QVBoxLayout(list);
    listLayout->setContentsMargins(0, 2, 0, 2);
    listLayout->setSpacing(2);

    QHash<qint64, PaperChoiceRow *> rows;
    QPushButton *acceptBtn = nullptr;
    auto refreshAccept = [&]() {
        if (!acceptBtn)
            return;
        const bool changes = chosen.has_value() && (!sameGroup || *chosen != firstGroup);
        acceptBtn->setEnabled(changes);
    };
    auto addRow = [&](qint64 groupId, const QString &label) {
        auto *row = new PaperChoiceRow(label, list);
        row->setProperty("groupId", QVariant::fromValue<qlonglong>(groupId));
        row->setChecked(chosen.has_value() && *chosen == groupId);
        connect(row, &QAbstractButton::clicked, &dialog, [&, groupId]() {
            chosen = groupId;
            refreshAccept();
        });
        rows.insert(groupId, row);
        listLayout->addWidget(row);
        return row;
    };
    addRow(0, L10n::ui(QStringLiteral("不分组（移出分组）")));
    for (const Collection &c : collections)
        addRow(c.id, c.name);
    listLayout->addStretch(1);
    scroll->setWidget(list);

    QPushButton *newBtn = dialog.addActionButton(L10n::ui(QStringLiteral("新建分组…")), PaperDialog::Secondary);
    connect(newBtn, &QPushButton::clicked, &dialog, [&]() {
        bool ok = false;
        const QString name = PaperDialog::getText(&dialog, L10n::ui(QStringLiteral("新建分组")),
                                                  L10n::ui(QStringLiteral("分组名称：")), &ok);
        const QString trimmed = name.trimmed();
        if (!ok || trimmed.isEmpty())
            return;
        for (const Collection &c : org.listCollections()) {
            if (c.name == trimmed) {
                if (PaperChoiceRow *row = rows.value(c.id, nullptr))
                    row->click();
                return;
            }
        }
        Collection c;
        c.name = trimmed;
        c.parentId = 0;
        c.kind = CollectionKind::Unordered;
        QString error;
        const qint64 newId = org.createCollection(c, &error);
        if (newId <= 0) {
            emit messageRequested(L10n::ui(QStringLiteral("新建分组失败：%1")).arg(error));
            return;
        }
        addRow(newId, c.name);
        if (PaperChoiceRow *row = rows.value(newId, nullptr))
            row->setChecked(true);
        chosen = newId;
        refreshAccept();
        listLayout->parentWidget()->adjustSize();
        scroll->ensureWidgetVisible(rows.value(newId));
    });

    acceptBtn = dialog.addFooter(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("移动")), PaperDialog::Primary);
    refreshAccept();
    if (dialog.exec() != QDialog::Accepted || !chosen.has_value())
        return -1;
    return *chosen;
}

void ShelfPage::addSelectedToCollection()
{
    if (!m_database || !m_database->isOpen())
        return;
    if (m_batchSelected.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("先点卡片勾选要分组的书")));
        return;
    }
    QList<qint64> ids = m_batchSelected.values();
    std::sort(ids.begin(), ids.end());
    const qint64 target = chooseGroupDialog(ids, L10n::ui(QStringLiteral("移到分组")));
    if (target < 0)
        return;

    QString error;
    assignBooksToGroup(ids, target, &error);
    QString targetName;
    if (target > 0) {
        OrganizationDao org(*m_database);
        const std::optional<Collection> c = org.findCollection(target);
        targetName = c ? c->name : QString();
    }
    if (target > 0)
        emit messageRequested(L10n::ui(QStringLiteral("已把 %1 本书移到分组「%2」")).arg(ids.size()).arg(targetName));
    else
        emit messageRequested(L10n::ui(QStringLiteral("已把 %1 本书移出分组")).arg(ids.size()));
    // 批量整理完成即退出勾选态，回到干净的书架
    setActionMode(false, false);
    reloadKeepingScroll();
}

void ShelfPage::splitSelectedEpisodes()
{
    if (!m_database || !m_database->isOpen())
        return;
    if (m_batchSelected.size() != 1) {
        emit messageRequested(L10n::ui(QStringLiteral("拆分分集时只勾选一本多集漫画")));
        return;
    }
    const qint64 bookId = *m_batchSelected.constBegin();
    const std::optional<Book> found = BookDao(*m_database).findById(bookId);
    if (!found || found->type != BookType::Comic) {
        emit messageRequested(L10n::ui(QStringLiteral("只有多集漫画可以拆分分集")));
        return;
    }
    const QList<BookFile> files = FileDao(*m_database).listByBook(bookId);
    if (files.size() <= 1) {
        emit messageRequested(L10n::ui(QStringLiteral("这本漫画只有一个分集，无需拆分")));
        return;
    }
    const QList<Chapter> chapters = ChapterDao(*m_database).listByBook(bookId);

    // 统一纸白弹窗：自绘标题行 / 勾选行 / 按钮，不出现系统原生标题栏与复选框
    PaperDialog dialog(this, L10n::ui(QStringLiteral("拆分分集")));
    dialog.setFixedWidth(452);

    auto *head = new QLabel(L10n::ui(QStringLiteral("从《%1》中拆出分集")).arg(found->title), &dialog);
    head->setObjectName(QStringLiteral("DialogHeading"));
    head->setWordWrap(true);
    dialog.bodyLayout()->addWidget(head);

    auto *hint = new QLabel(L10n::ui(QStringLiteral("勾选要拆出的分集，拆出后成为独立书籍；原文件不会删除。至少留下一集。")), &dialog);
    hint->setObjectName(QStringLiteral("DialogHint"));
    hint->setWordWrap(true);
    dialog.bodyLayout()->addWidget(hint);

    auto *scroll = new QScrollArea(&dialog);
    scroll->setObjectName(QStringLiteral("DialogScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedHeight(qMin(286, files.size() * 34 + 8));
    scroll->viewport()->setObjectName(QStringLiteral("DialogScrollViewport"));
    Theme::setStyle(scroll->viewport(), QStringLiteral("#DialogScrollViewport { background: transparent; }"));
    auto *content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("DialogScrollContent"));
    Theme::setStyle(content, QStringLiteral("#DialogScrollContent { background: transparent; }"));
    auto *listLayout = new QVBoxLayout(content);
    listLayout->setContentsMargins(4, 4, 4, 4);
    listLayout->setSpacing(0);
    scroll->setWidget(content);
    dialog.bodyLayout()->addWidget(scroll);

    QList<QPair<qint64, PaperCheckRow *>> checks;
    for (int i = 0; i < files.size(); ++i) {
        const BookFile &f = files.at(i);
        QString title;
        for (const Chapter &c : chapters) {
            if (c.fileId == f.id && !c.title.trimmed().isEmpty()
                    && c.title != QStringLiteral("全一话")) {
                title = c.title.trimmed();
                break;
            }
        }
        if (title.isEmpty()) {
            const QFileInfo fi(f.path);
            title = f.kind == FileKind::Folder ? fi.fileName() : fi.completeBaseName();
        }
        if (title.trimmed().isEmpty())
            title = L10n::ui(QStringLiteral("第 %1 集")).arg(i + 1);
        auto *row = new PaperCheckRow(QStringLiteral("%1. %2").arg(i + 1).arg(title), content);
        listLayout->addWidget(row);
        checks.append(qMakePair(f.id, row));
    }
    listLayout->addStretch(1);

    auto *okBtn = dialog.addFooter(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("拆出所选")));
    Q_UNUSED(okBtn)
    if (dialog.exec() != QDialog::Accepted)
        return;

    QList<qint64> chosenIds;
    for (const auto &entry : checks) {
        if (entry.second->isChecked())
            chosenIds.append(entry.first);
    }
    if (chosenIds.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("还没有勾选要拆出的分集")));
        return;
    }
    if (chosenIds.size() >= files.size()) {
        emit messageRequested(L10n::ui(QStringLiteral("至少要留下一集，不能把所有分集都拆出去")));
        return;
    }
    ImportOptions opts;
    if (m_settings)
        opts.zipEncoding = m_settings->zipEncoding();
    ImportService service(*m_database, m_libraryRoot, opts);
    int detached = 0;
    QString lastError;
    for (qint64 fid : chosenIds) {
        QString msg, error;
        if (service.detachEpisode(bookId, fid, nullptr, &msg, &error))
            ++detached;
        else
            lastError = error;
    }
    setBatchMode(false);
    reload();
    if (detached > 0)
        emit messageRequested(L10n::ui(QStringLiteral("已把 %1 集拆出为独立书籍")).arg(detached));
    else
        emit messageRequested(L10n::ui(QStringLiteral("拆分分集失败：%1")).arg(lastError));
}

void ShelfPage::convertSelectedTitles(bool toTraditional)
{
    if (m_batchSelected.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("先点卡片勾选要转换的书")));
        return;
    }
    convertBooks(m_batchSelected.values(), toTraditional);
}

void ShelfPage::convertBooks(const QList<qint64> &bookIds, bool toTraditional)
{
    if (!m_database || !m_database->isOpen())
        return;
    if (bookIds.isEmpty()) {
        emit messageRequested(L10n::ui(QStringLiteral("当前列表没有可转换的书")));
        return;
    }
    const QString target = toTraditional ? L10n::ui(QStringLiteral("繁体")) : L10n::ui(QStringLiteral("简体"));
    BookDao dao(*m_database);
    int changed = 0;
    int failed = 0;
    bool wroteAny = false;
    QString firstError;
    for (qint64 id : bookIds) {
        const std::optional<Book> found = dao.findById(id);
        if (!found)
            continue;
        Book book = *found;
        const QString newTitle = toTraditional ? MetadataTools::toTraditional(book.title)
                                               : MetadataTools::toSimplified(book.title);
        const QString newAuthor = toTraditional ? MetadataTools::toTraditional(book.author)
                                                : MetadataTools::toSimplified(book.author);
        if (newTitle == book.title && newAuthor == book.author)
            continue;
        book.title = newTitle;
        book.author = newAuthor;
        QString error;
        if (dao.update(book, &error)) {
            ++changed;
            wroteAny = true;
        } else {
            ++failed;
            if (firstError.isEmpty())
                firstError = error;
        }
    }
    if (wroteAny)
        refreshEntriesInPlace();   // 原地更新卡片文字，不重建卡片，避免整架闪烁
    if (failed > 0) {
        emit messageRequested(L10n::ui(QStringLiteral("转换了 %1 本，%2 本写入失败：%3"))
                              .arg(changed).arg(failed).arg(firstError));
    } else if (changed == 0) {
        emit messageRequested(L10n::ui(QStringLiteral("已经是%1，无需转换")).arg(target));
    } else {
        emit messageRequested(L10n::ui(QStringLiteral("已把 %1 本书转为%2")).arg(changed).arg(target));
    }
}

void ShelfPage::refreshEntriesInPlace()
{
    if (!m_database || !m_database->isOpen() || !m_cardsHost)
        return;
    BookDao dao(*m_database);
    for (ShelfEntry &entry : m_entries) {
        const std::optional<Book> fresh = dao.findById(entry.summary.book.id);
        if (!fresh)
            continue;
        entry.summary.book.title = fresh->title;
        entry.summary.book.author = fresh->author;
        entry.summary.book.originalTitle = fresh->originalTitle;
    }

    // 按新的排序规则（仅按标题排序时顺序可能变化）重排现有卡片，不删除控件
    if (m_sortMode == ShelfQuery::Sort::TitleAsc) {
        std::stable_sort(m_entries.begin(), m_entries.end(), [](const ShelfEntry &a, const ShelfEntry &b) {
            const int cmp = QString::compare(a.summary.book.title, b.summary.book.title, Qt::CaseInsensitive);
            return cmp != 0 ? cmp < 0 : a.summary.book.id < b.summary.book.id;
        });
    }

    const QList<BookCard *> cards = m_cardsHost->findChildren<BookCard *>();
    QHash<qint64, BookCard *> cardById;
    for (BookCard *card : cards) {
        cardById.insert(card->bookId(), card);
        const ShelfEntry *entry = findEntry(card->bookId());
        if (!entry)
            continue;
        const Book &book = entry->summary.book;
        const QString newTitle = book.title;
        for (const char *name : {"ShelfTitle", "CardTitle"}) {
            if (auto *title = card->findChild<QLabel *>(QString::fromLatin1(name))) {
                if (title->text() != newTitle) {
                    title->setText(newTitle);
                    title->setToolTip(newTitle);
                    title->update();
                }
            }
        }
        if (auto *meta = card->findChild<QLabel *>(QStringLiteral("CardMeta"))) {
            const QString newMeta = entryMetaText(*entry);
            if (meta->text() != newMeta)
                meta->setText(newMeta);
        }
        const QList<CoverPlaceholder *> covers = card->findChildren<CoverPlaceholder *>();
        for (CoverPlaceholder *cover : covers) {
            if (!cover->hasCoverImage() && cover->title() != newTitle)
                cover->setTitle(newTitle);
        }
    }

    if (m_sortMode == ShelfQuery::Sort::TitleAsc && !cards.isEmpty()) {
        m_items = buildItems(m_entries);
        QWidget *host = cards.first()->parentWidget();
        QLayout *layout = host ? host->layout() : nullptr;
        if (auto *grid = qobject_cast<QGridLayout *>(layout)) {
            while (QLayoutItem *item = grid->takeAt(0))
                delete item;
            const int cols = qBound(2, m_gridColumns, 4);
            for (int c = 0; c < 4; ++c)
                grid->setColumnStretch(c, 0);
            for (int c = 0; c < cols; ++c)
                grid->setColumnStretch(c, 1);
            for (int i = 0; i < m_items.size(); ++i) {
                const ShelfItem &it = m_items.at(i);
                const qint64 key = it.isGroup() ? -it.groupId : it.members.first().summary.book.id;
                if (BookCard *card = cardById.value(key))
                    grid->addWidget(card, i / cols, i % cols);
            }
        } else if (auto *list = qobject_cast<QVBoxLayout *>(layout)) {
            while (QLayoutItem *item = list->takeAt(0))
                delete item;
            for (const ShelfItem &it : m_items) {
                const qint64 key = it.isGroup() ? -it.groupId : it.members.first().summary.book.id;
                if (BookCard *card = cardById.value(key))
                    list->addWidget(card);
            }
        }
    }
    viewport()->update();
}

void ShelfPage::removeBookWithConfirm(qint64 bookId)
{
    if (!m_database || !m_database->isOpen())
        return;
    const std::optional<Book> book = BookDao(*m_database).findById(bookId);
    if (!book)
        return;

    if (!PaperDialog::confirm(this, L10n::ui(QStringLiteral("从书库移除")),
                              L10n::ui(QStringLiteral("要把《%1》从书库移除吗？")).arg(book->title),
                              L10n::ui(QStringLiteral("书库内保存的副本和封面会一起删除；link 方式引用的原始文件不会被删除。")),
                              L10n::ui(QStringLiteral("移除")), true))
        return;

    const QList<BookFile> files = FileDao(*m_database).listByBook(bookId);
    const QString coverPath = book->coverPath;
    const QList<BookCover> savedCovers = CoverDao(*m_database).listByBook(bookId);

    QString error;
    if (!BookDao(*m_database).remove(bookId, &error)) {
        emit messageRequested(L10n::ui(QStringLiteral("移除失败：%1")).arg(error));
        return;
    }

    // 删除书库自己管理的副本（files/ 下）；link 引用仓库外的原文件一律不碰
    const QString filesDir = QDir(m_libraryRoot).filePath(QStringLiteral("files"));
    const QString coversDir = QDir(m_libraryRoot).filePath(QStringLiteral("covers"));
    for (const BookFile &file : files) {
        if (!pathIsUnder(file.path, filesDir))
            continue;
        const QString path = QDir::cleanPath(file.path);
        if (QFileInfo(path).isDir()) {
            QDir(path).removeRecursively();
        } else {
            QFile::remove(path);
            QDir().rmdir(QFileInfo(path).absolutePath());   // 只删除空的 files/<md5> 目录
        }
    }
    if (!coverPath.isEmpty() && pathIsUnder(coverPath, coversDir))
        QFile::remove(coverPath);
    // 封面管理里保存的其他封面（自动提取 / 手动指定 / 页面提取）也一并清掉，只删书库 covers/ 下的文件
    for (const BookCover &cover : savedCovers) {
        if (!cover.path.isEmpty() && pathIsUnder(cover.path, coversDir))
            QFile::remove(cover.path);
    }

    reload();
    emit messageRequested(L10n::ui(QStringLiteral("已从书库移除《%1》")).arg(book->title));
}

#include "ShelfPage.moc"
