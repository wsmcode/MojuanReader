#include "BookDetailPage.h"

#include "../CoverPlaceholder.h"
#include "../Glyphs.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/OrganizationDao.h"
#include "data/TagCatalog.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;

/** 简单的自动换行布局：标签胶囊一行放不下时折到下一行 */
class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(QWidget *parent = nullptr, int hSpacing = 6, int vSpacing = 6)
        : QLayout(parent)
        , m_hSpace(hSpacing)
        , m_vSpace(vSpacing)
    {
    }

    ~FlowLayout() override
    {
        while (QLayoutItem *item = takeAt(0))
            delete item;
    }

    void addItem(QLayoutItem *item) override { m_items.append(item); }
    int horizontalSpacing() const { return m_hSpace; }
    int verticalSpacing() const { return m_vSpace; }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return doLayout(QRect(0, 0, width, 0), true); }
    bool isEmpty() const override { return m_items.isEmpty(); }
    int count() const override { return m_items.size(); }
    QLayoutItem *itemAt(int index) const override { return m_items.value(index); }

    QLayoutItem *takeAt(int index) override
    {
        if (index >= 0 && index < m_items.size())
            return m_items.takeAt(index);
        return nullptr;
    }

    void setGeometry(const QRect &rect) override
    {
        QLayout::setGeometry(rect);
        doLayout(rect, false);
    }

    QSize sizeHint() const override { return minimumSize(); }

    QSize minimumSize() const override
    {
        QSize size;
        for (QLayoutItem *item : m_items)
            size = size.expandedTo(item->minimumSize());
        const QMargins m = contentsMargins();
        size += QSize(m.left() + m.right(), m.top() + m.bottom());
        return size;
    }

private:
    int doLayout(const QRect &rect, bool testOnly) const
    {
        const QMargins m = contentsMargins();
        const QRect effective = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
        int x = effective.x();
        int y = effective.y();
        int lineHeight = 0;
        for (QLayoutItem *item : m_items) {
            const QSize hint = item->sizeHint();
            int nextX = x + hint.width() + m_hSpace;
            if (nextX - m_hSpace > effective.right() && lineHeight > 0) {
                x = effective.x();
                y += lineHeight + m_vSpace;
                nextX = x + hint.width() + m_hSpace;
                lineHeight = 0;
            }
            if (!testOnly)
                item->setGeometry(QRect(QPoint(x, y), hint));
            x = nextX;
            lineHeight = qMax(lineHeight, hint.height());
        }
        return y + lineHeight - rect.y() + m.bottom();
    }

    QList<QLayoutItem *> m_items;
    int m_hSpace = 6;
    int m_vSpace = 6;
};

QString typeText(BookType type)
{
    return type == BookType::Novel ? QStringLiteral("小说") : QStringLiteral("漫画");
}

QString kindText(FileKind kind)
{
    switch (kind) {
    case FileKind::Folder: return QStringLiteral("文件夹");
    case FileKind::Zip:    return QStringLiteral("ZIP 压缩包");
    case FileKind::Cbz:    return QStringLiteral("CBZ 漫画包");
    case FileKind::Txt:    return QStringLiteral("TXT 文本");
    case FileKind::Epub:   return QStringLiteral("EPUB 电子书");
    default:               return QStringLiteral("其他");
    }
}

QString formatSize(qint64 bytes)
{
    if (bytes <= 0)
        return QStringLiteral("—");
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(objectName);
    return label;
}

void clearLayoutItems(QLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
}

} // namespace

BookDetailPage::BookDetailPage(Database *database, QWidget *parent)
    : QScrollArea(parent)
    , m_database(database)
{
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 只让视口本身透明；不要写 "background: transparent" 裸规则，否则会级联到页面里所有子控件，
    // 把主按钮 / 标签胶囊等自己 QSS 里的背景色也一起盖成透明
    viewport()->setObjectName(QStringLiteral("PageViewport"));
    viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));

    buildUi();
}

void BookDetailPage::buildUi()
{
    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);

    auto *root = new QVBoxLayout(canvas);
    root->setContentsMargins(34, kContentTop, 34, 44);
    root->setSpacing(16);

    // ---------- 页头 ----------
    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(QStringLiteral("简介"), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(QStringLiteral("查看书籍信息，整理简介、标签与收藏评分；默认只读，点「编辑」才可修改"),
                                  QStringLiteral("PageSub"), canvas));
    root->addLayout(titleCol);

    // ---------- 顶部卡片：封面 + 标题 / 收藏评分 / 操作 ----------
    auto *hero = new QFrame(canvas);
    hero->setObjectName(QStringLiteral("Card"));
    auto *hl = new QHBoxLayout(hero);
    hl->setContentsMargins(26, 24, 26, 24);
    hl->setSpacing(26);

    auto *coverFrame = new QFrame(hero);
    coverFrame->setObjectName(QStringLiteral("CoverFrame"));
    auto *coverLay = new QVBoxLayout(coverFrame);
    coverLay->setContentsMargins(10, 10, 10, 10);
    coverLay->setSpacing(0);
    m_cover = new CoverPlaceholder(QString(), coverFrame);
    m_cover->setFixedSize(236, 332);
    coverLay->addWidget(m_cover);
    hl->addWidget(coverFrame, 0, Qt::AlignTop);

    auto *col = new QVBoxLayout;
    col->setSpacing(10);

    auto *badgeRow = new QHBoxLayout;
    badgeRow->setSpacing(6);
    m_typeBadge = makeLabel(QString(), QStringLiteral("TypeBadgeMuted"), hero);
    m_typeBadge->setAlignment(Qt::AlignCenter);
    m_typeBadge->setFixedHeight(20);
    m_typeBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_kindBadge = makeLabel(QString(), QStringLiteral("TypeBadgeMuted"), hero);
    m_kindBadge->setAlignment(Qt::AlignCenter);
    m_kindBadge->setFixedHeight(20);
    m_kindBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_sourceBadge = makeLabel(QStringLiteral("本地"), QStringLiteral("TypeBadgeMuted"), hero);
    m_sourceBadge->setAlignment(Qt::AlignCenter);
    m_sourceBadge->setFixedHeight(20);
    m_sourceBadge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    badgeRow->addWidget(m_typeBadge);
    badgeRow->addWidget(m_kindBadge);
    badgeRow->addWidget(m_sourceBadge);
    badgeRow->addStretch(1);
    col->addLayout(badgeRow);

    m_titleLabel = makeLabel(QString(), QStringLiteral("DetailHeroTitle"), hero);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    col->addWidget(m_titleLabel);

    m_metaLineLabel = makeLabel(QString(), QStringLiteral("DetailMeta"), hero);
    m_metaLineLabel->setWordWrap(true);
    col->addWidget(m_metaLineLabel);

    col->addSpacing(4);
    auto *starRow = new QHBoxLayout;
    starRow->setSpacing(4);
    starRow->addWidget(makeLabel(QStringLiteral("收藏 / 评分"), QStringLiteral("FieldLabel"), hero));
    starRow->addSpacing(6);
    for (int i = 0; i < 5; ++i) {
        auto *star = new QToolButton(hero);
        star->setObjectName(QStringLiteral("StarBtn"));
        star->setText(QStringLiteral("★"));
        star->setFixedSize(28, 28);
        star->setCursor(Qt::PointingHandCursor);
        star->setFocusPolicy(Qt::NoFocus);
        star->setToolTip(QStringLiteral("点击设为 %1 星（再点一次清除）").arg(i + 1));
        star->installEventFilter(this);
        connect(star, &QToolButton::clicked, this, [this, i] {
            if (!m_book)
                return;
            const int clicked = i + 1;
            // 点当前星级会清除（回到 0 未收藏）
            setFavoriteLevel(m_book->favoriteLevel == clicked ? 0 : clicked);
        });
        m_starButtons.append(star);
        starRow->addWidget(star);
    }
    starRow->addSpacing(8);
    m_favoriteState = makeLabel(QString(), QStringLiteral("FavoriteState"), hero);
    starRow->addWidget(m_favoriteState);
    starRow->addStretch(1);
    col->addLayout(starRow);

    col->addStretch(1);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);
    m_readBtn = new QPushButton(QStringLiteral("开始阅读"), hero);
    m_readBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_readBtn->setCursor(Qt::PointingHandCursor);
    m_readBtn->setFocusPolicy(Qt::NoFocus);
    m_readBtn->setFixedHeight(34);
    connect(m_readBtn, &QPushButton::clicked, this, [this] {
        emit messageRequested(QStringLiteral("阅读窗口将在第 10 / 11 步接入"));
    });
    m_revealBtn = new QPushButton(QStringLiteral("在文件夹中显示"), hero);
    m_revealBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_revealBtn->setCursor(Qt::PointingHandCursor);
    m_revealBtn->setFocusPolicy(Qt::NoFocus);
    m_revealBtn->setFixedHeight(34);
    connect(m_revealBtn, &QPushButton::clicked, this, &BookDetailPage::revealInFolder);
    actionRow->addWidget(m_readBtn);
    actionRow->addWidget(m_revealBtn);
    actionRow->addStretch(1);
    col->addLayout(actionRow);

    hl->addLayout(col, 1);
    root->addWidget(hero);

    // ---------- 中部两栏：左侧简介（默认只读，点编辑进入修改），右侧文件信息 ----------
    auto *body = new QHBoxLayout;
    body->setSpacing(16);

    auto *introCard = new QFrame(canvas);
    introCard->setObjectName(QStringLiteral("Card"));
    auto *el = new QVBoxLayout(introCard);
    el->setContentsMargins(24, 22, 24, 22);
    el->setSpacing(12);

    auto *introHead = new QHBoxLayout;
    introHead->setSpacing(8);
    introHead->addWidget(makeLabel(QStringLiteral("简介"), QStringLiteral("SectionTitle"), introCard));
    introHead->addStretch(1);
    m_editBtn = new QPushButton(QStringLiteral(" 编辑"), introCard);
    m_editBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_editBtn->setIcon(Glyphs::makeIcon(Glyphs::Edit, Theme::kInkSoft, 12));
    m_editBtn->setIconSize(QSize(13, 13));
    m_editBtn->setCursor(Qt::PointingHandCursor);
    m_editBtn->setFocusPolicy(Qt::NoFocus);
    m_editBtn->setFixedHeight(30);
    m_editBtn->setToolTip(QStringLiteral("编辑标题、作者与简介"));
    connect(m_editBtn, &QPushButton::clicked, this, &BookDetailPage::enterEditMode);
    introHead->addWidget(m_editBtn);
    el->addLayout(introHead);

    // 只读视图：干净的正文显示，不出现任何输入框
    m_readView = new QWidget(introCard);
    auto *readLay = new QVBoxLayout(m_readView);
    readLay->setContentsMargins(0, 0, 0, 0);
    readLay->setSpacing(0);
    m_descDisplay = makeLabel(QString(), QStringLiteral("DescText"), m_readView);
    m_descDisplay->setTextFormat(Qt::PlainText);
    m_descDisplay->setWordWrap(true);
    m_descDisplay->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_descDisplay->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    readLay->addWidget(m_descDisplay);
    readLay->addStretch(1);

    // 编辑视图：只有点了「编辑」才显示
    m_editView = new QWidget(introCard);
    auto *fl = new QVBoxLayout(m_editView);
    fl->setContentsMargins(0, 0, 0, 0);
    fl->setSpacing(7);
    fl->addWidget(makeLabel(QStringLiteral("正在编辑：修改后点「保存修改」，点「取消」放弃本次改动"),
                            QStringLiteral("SectionHint"), m_editView));
    fl->addSpacing(2);

    fl->addWidget(makeLabel(QStringLiteral("标题"), QStringLiteral("FieldLabel"), m_editView));
    m_titleEdit = new QLineEdit(m_editView);
    m_titleEdit->setObjectName(QStringLiteral("Field"));
    m_titleEdit->setPlaceholderText(QStringLiteral("输入书名"));
    m_titleEdit->setFixedHeight(34);
    fl->addWidget(m_titleEdit);

    fl->addSpacing(2);
    fl->addWidget(makeLabel(QStringLiteral("作者"), QStringLiteral("FieldLabel"), m_editView));
    m_authorEdit = new QLineEdit(m_editView);
    m_authorEdit->setObjectName(QStringLiteral("Field"));
    m_authorEdit->setPlaceholderText(QStringLiteral("可留空"));
    m_authorEdit->setFixedHeight(34);
    fl->addWidget(m_authorEdit);

    fl->addSpacing(2);
    fl->addWidget(makeLabel(QStringLiteral("简介"), QStringLiteral("FieldLabel"), m_editView));
    m_descEdit = new QPlainTextEdit(m_editView);
    m_descEdit->setObjectName(QStringLiteral("DescEdit"));
    m_descEdit->setPlaceholderText(QStringLiteral("写一段介绍吧…"));
    m_descEdit->setMinimumHeight(150);
    m_descEdit->setTabChangesFocus(true);
    fl->addWidget(m_descEdit, 1);

    fl->addSpacing(4);
    auto *editButtons = new QHBoxLayout;
    editButtons->setSpacing(8);
    editButtons->addStretch(1);
    m_cancelEditBtn = new QPushButton(QStringLiteral("取消"), m_editView);
    m_cancelEditBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_cancelEditBtn->setCursor(Qt::PointingHandCursor);
    m_cancelEditBtn->setFocusPolicy(Qt::NoFocus);
    m_cancelEditBtn->setFixedHeight(32);
    connect(m_cancelEditBtn, &QPushButton::clicked, this, &BookDetailPage::leaveEditMode);
    m_saveBtn = new QPushButton(QStringLiteral("保存修改"), m_editView);
    m_saveBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_saveBtn->setCursor(Qt::PointingHandCursor);
    m_saveBtn->setFocusPolicy(Qt::NoFocus);
    m_saveBtn->setFixedHeight(32);
    connect(m_saveBtn, &QPushButton::clicked, this, &BookDetailPage::saveChanges);
    editButtons->addWidget(m_cancelEditBtn);
    editButtons->addWidget(m_saveBtn);
    fl->addLayout(editButtons);

    m_editView->hide();
    el->addWidget(m_readView, 1);
    el->addWidget(m_editView, 1);

    body->addWidget(introCard, 3);

    auto *infoCard = new QFrame(canvas);
    infoCard->setObjectName(QStringLiteral("Card"));
    auto *il = new QVBoxLayout(infoCard);
    il->setContentsMargins(24, 22, 24, 22);
    il->setSpacing(12);
    il->addWidget(makeLabel(QStringLiteral("文件信息"), QStringLiteral("SectionTitle"), infoCard));

    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(9);
    grid->setColumnStretch(1, 1);

    auto addInfoRow = [infoCard, grid](int row, const QString &name, QLabel *value) {
        auto *key = makeLabel(name, QStringLiteral("RowMeta"), infoCard);
        key->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        grid->addWidget(key, row, 0, Qt::AlignTop);
        value->setWordWrap(true);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(value, row, 1);
    };

    m_infoType = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoFormat = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoCount = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoSize = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoAdded = makeLabel(QString(), QStringLiteral("InfoValue"), infoCard);
    m_infoPath = makeLabel(QString(), QStringLiteral("PathValue"), infoCard);
    addInfoRow(0, QStringLiteral("类型"), m_infoType);
    addInfoRow(1, QStringLiteral("格式"), m_infoFormat);
    addInfoRow(2, QStringLiteral("页数 / 章节"), m_infoCount);
    addInfoRow(3, QStringLiteral("大小"), m_infoSize);
    addInfoRow(4, QStringLiteral("导入时间"), m_infoAdded);
    addInfoRow(5, QStringLiteral("文件路径"), m_infoPath);
    il->addLayout(grid);
    il->addStretch(1);

    body->addWidget(infoCard, 2, Qt::AlignTop);
    root->addLayout(body);

    // ---------- 标签卡片（通栏）：已选标签 + 现成标签池 + 自定义 ----------
    auto *tagsCard = new QFrame(canvas);
    tagsCard->setObjectName(QStringLiteral("Card"));
    auto *tl = new QVBoxLayout(tagsCard);
    tl->setContentsMargins(24, 22, 24, 22);
    tl->setSpacing(8);

    auto *tagsHead = new QHBoxLayout;
    tagsHead->setSpacing(8);
    tagsHead->addWidget(makeLabel(QStringLiteral("标签"), QStringLiteral("SectionTitle"), tagsCard));
    m_tagCountLabel = makeLabel(QStringLiteral("已选 0"), QStringLiteral("Pill"), tagsCard);
    m_tagCountLabel->setAlignment(Qt::AlignCenter);
    m_tagCountLabel->setFixedHeight(22);
    m_tagCountLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    tagsHead->addWidget(m_tagCountLabel);
    tagsHead->addStretch(1);
    tl->addLayout(tagsHead);
    tl->addWidget(makeLabel(QStringLiteral("点击下方标签库即可添加或移除；已选标签也可以直接点 × 移除"),
                            QStringLiteral("SectionHint"), tagsCard));
    tl->addSpacing(2);

    tl->addWidget(makeLabel(QStringLiteral("已选标签"), QStringLiteral("FieldLabel"), tagsCard));
    m_tagsHost = new QWidget(tagsCard);
    m_tagsHost->setMinimumHeight(26);   // 空状态 / 一行标签高度一致，加第一枚标签时下方不抖动
    m_tagsLayout = new FlowLayout(m_tagsHost, 6, 6);
    m_tagsLayout->setContentsMargins(0, 0, 0, 0);
    tl->addWidget(m_tagsHost);

    tl->addSpacing(4);
    auto *line = new QFrame(tagsCard);
    line->setObjectName(QStringLiteral("SettingLine"));
    line->setFixedHeight(1);
    tl->addWidget(line);
    tl->addSpacing(4);

    auto *poolHead = new QHBoxLayout;
    poolHead->setSpacing(8);
    poolHead->addWidget(makeLabel(QStringLiteral("标签库"), QStringLiteral("FieldLabel"), tagsCard));
    m_poolTitleLabel = makeLabel(QStringLiteral("漫画常用标签"), QStringLiteral("RowMeta"), tagsCard);
    poolHead->addWidget(m_poolTitleLabel);
    poolHead->addStretch(1);
    tl->addLayout(poolHead);

    m_poolHost = new QWidget(tagsCard);
    m_poolLayout = new QVBoxLayout(m_poolHost);
    m_poolLayout->setContentsMargins(0, 0, 0, 0);
    m_poolLayout->setSpacing(8);
    tl->addWidget(m_poolHost);

    tl->addSpacing(4);
    tl->addWidget(makeLabel(QStringLiteral("没有想要的？可以添加自定义标签："),
                            QStringLiteral("SectionHint"), tagsCard));
    auto *customRow = new QHBoxLayout;
    customRow->setSpacing(8);
    m_tagEdit = new QLineEdit(tagsCard);
    m_tagEdit->setObjectName(QStringLiteral("Field"));
    m_tagEdit->setPlaceholderText(QStringLiteral("输入自定义标签，例如：想重看、朋友推荐…"));
    m_tagEdit->setFixedHeight(32);
    m_addTagBtn = new QPushButton(QStringLiteral("添加"), tagsCard);
    m_addTagBtn->setObjectName(QStringLiteral("GhostBtn"));
    m_addTagBtn->setCursor(Qt::PointingHandCursor);
    m_addTagBtn->setFocusPolicy(Qt::NoFocus);
    m_addTagBtn->setFixedHeight(32);
    customRow->addWidget(m_tagEdit, 1);
    customRow->addWidget(m_addTagBtn);
    tl->addLayout(customRow);
    connect(m_tagEdit, &QLineEdit::returnPressed, this, &BookDetailPage::addCustomTag);
    connect(m_addTagBtn, &QPushButton::clicked, this, &BookDetailPage::addCustomTag);

    root->addWidget(tagsCard);
    root->addStretch(1);
}

bool BookDetailPage::loadBook(qint64 bookId)
{
    m_bookId = bookId;
    m_hoverStar = 0;
    if (m_tagEdit)
        m_tagEdit->clear();
    if (!m_database || !m_database->isOpen()) {
        emit messageRequested(QStringLiteral("书库数据库未打开"));
        return false;
    }

    QString error;
    const std::optional<Book> book = BookDao(*m_database).findById(bookId, &error);
    if (!book) {
        emit messageRequested(error.isEmpty() ? QStringLiteral("条目不存在或已被移除")
                                               : QStringLiteral("读取简介失败：%1").arg(error));
        return false;
    }
    m_book = *book;
    m_files = FileDao(*m_database).listByBook(bookId);

    // 先把编辑框填好，但始终回到只读视图
    {
        const QSignalBlocker b1(m_titleEdit);
        const QSignalBlocker b2(m_authorEdit);
        const QSignalBlocker b3(m_descEdit);
        m_titleEdit->setText(m_book->title);
        m_authorEdit->setText(m_book->author);
        m_descEdit->setPlainText(m_book->description);
    }
    leaveEditMode();
    refreshHeader();
    refreshTags();
    verticalScrollBar()->setValue(0);
    return true;
}

void BookDetailPage::refreshHeader()
{
    if (!m_book)
        return;
    const Book &book = *m_book;

    m_typeBadge->setText(typeText(book.type));
    m_typeBadge->setObjectName(book.type == BookType::Novel ? QStringLiteral("TypeBadge")
                                                            : QStringLiteral("TypeBadgeMuted"));
    m_typeBadge->style()->unpolish(m_typeBadge);
    m_typeBadge->style()->polish(m_typeBadge);

    m_kindBadge->setText(m_files.isEmpty() ? QStringLiteral("未知格式")
                                           : kindText(m_files.first().kind));
    m_sourceBadge->setText(QStringLiteral("来源：本地"));

    m_titleLabel->setText(book.title);
    QStringList meta;
    if (!book.author.isEmpty())
        meta << QStringLiteral("作者：%1").arg(book.author);
    if (!book.publishedOn.isEmpty())
        meta << QStringLiteral("出版：%1").arg(book.publishedOn);
    if (!book.originalTitle.isEmpty())
        meta << QStringLiteral("原名：%1").arg(book.originalTitle);
    m_metaLineLabel->setText(meta.isEmpty() ? QStringLiteral("暂无作者与出版信息")
                                            : meta.join(QStringLiteral("  ·  ")));

    m_cover->setTitle(book.title);
    if (!book.coverPath.isEmpty()) {
        const QPixmap pixmap(book.coverPath);
        m_cover->setCoverPixmap(pixmap);
    } else {
        m_cover->setCoverPixmap(QPixmap());
    }

    refreshReadView();
    refreshStars();
    refreshFileInfo();
}

void BookDetailPage::refreshReadView()
{
    if (!m_book || !m_descDisplay)
        return;
    const QString text = m_book->description;
    const bool empty = text.trimmed().isEmpty();
    m_descDisplay->setText(empty ? QStringLiteral("还没有简介，点击右上角「编辑」补上一段介绍。") : text);
    if (m_descDisplay->property("empty").toBool() != empty) {
        m_descDisplay->setProperty("empty", empty);
        m_descDisplay->style()->unpolish(m_descDisplay);
        m_descDisplay->style()->polish(m_descDisplay);
        m_descDisplay->update();
    }
}

void BookDetailPage::refreshFileInfo()
{
    if (!m_book)
        return;
    const Book &book = *m_book;

    m_infoType->setText(typeText(book.type));

    if (m_files.isEmpty()) {
        m_infoFormat->setText(QStringLiteral("—"));
        m_infoPath->setText(QStringLiteral("—"));
        m_infoPath->setToolTip(QString());
    } else {
        QString fmt = kindText(m_files.first().kind);
        if (m_files.size() > 1)
            fmt += QStringLiteral("（共 %1 个文件）").arg(m_files.size());
        m_infoFormat->setText(fmt);
        const QString native = QDir::toNativeSeparators(m_files.first().path);
        m_infoPath->setText(native);
        m_infoPath->setToolTip(native);
    }

    const QList<Chapter> chapters = m_database ? ChapterDao(*m_database).listByBook(m_bookId)
                                               : QList<Chapter>();
    if (book.type == BookType::Novel) {
        if (chapters.isEmpty()) {
            m_infoCount->setText(QStringLiteral("—"));
        } else {
            qint64 words = 0;
            for (const Chapter &c : chapters)
                words += c.wordCount;
            m_infoCount->setText(QStringLiteral("%1 章 · %2 字").arg(chapters.size()).arg(words));
        }
    } else {
        const int pages = chapters.isEmpty() ? 0 : chapters.first().wordCount;
        m_infoCount->setText(pages > 0 ? QStringLiteral("%1 页").arg(pages) : QStringLiteral("—"));
    }

    qint64 totalSize = 0;
    for (const BookFile &file : m_files)
        totalSize += file.fileSize;
    m_infoSize->setText(formatSize(totalSize));

    if (book.createdAt > 0) {
        m_infoAdded->setText(QDateTime::fromSecsSinceEpoch(book.createdAt)
                                 .toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    } else {
        m_infoAdded->setText(QStringLiteral("—"));
    }
}

void BookDetailPage::refreshStars()
{
    if (!m_book)
        return;
    const int level = qBound(0, m_book->favoriteLevel, 5);
    const int shown = m_hoverStar > 0 ? m_hoverStar : level;
    for (int i = 0; i < m_starButtons.size(); ++i) {
        QToolButton *star = m_starButtons.at(i);
        const bool filled = i < shown;
        if (star->property("filled").toBool() != filled) {
            star->setProperty("filled", filled);
            star->style()->unpolish(star);
            star->style()->polish(star);
            star->update();
        }
    }
    if (level > 0)
        m_favoriteState->setText(QStringLiteral("已收藏 · %1 星").arg(level));
    else
        m_favoriteState->setText(QStringLiteral("未收藏"));
    const bool active = level > 0;
    if (m_favoriteState->property("active").toBool() != active) {
        m_favoriteState->setProperty("active", active);
        m_favoriteState->style()->unpolish(m_favoriteState);
        m_favoriteState->style()->polish(m_favoriteState);
        m_favoriteState->update();
    }
}

bool BookDetailPage::isTagAttached(const QString &name) const
{
    for (const Tag &tag : m_tags) {
        if (tag.name.compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

void BookDetailPage::refreshTags()
{
    clearLayoutItems(m_tagsLayout);

    m_tags = (m_database && m_database->isOpen() && m_bookId > 0)
            ? OrganizationDao(*m_database).tagsForBook(m_bookId)
            : QList<Tag>();

    if (m_tagCountLabel)
        m_tagCountLabel->setText(QStringLiteral("已选 %1").arg(m_tags.size()));

    if (m_tags.isEmpty()) {
        m_tagsLayout->addWidget(makeLabel(QStringLiteral("还没有标签，从下面的标签库挑几个吧"),
                                          QStringLiteral("SectionHint"), m_tagsHost));
    } else {
        for (const Tag &tag : m_tags) {
            auto *chip = new QPushButton(QStringLiteral("# %1   ×").arg(tag.name), m_tagsHost);
            chip->setObjectName(QStringLiteral("TagChip"));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            chip->setToolTip(QStringLiteral("点击移除标签「%1」").arg(tag.name));
            const qint64 tagId = tag.id;
            connect(chip, &QPushButton::clicked, this, [this, tagId] { removeTag(tagId); });
            m_tagsLayout->addWidget(chip);
        }
    }
    m_tagsHost->updateGeometry();
    rebuildTagPool();
}

void BookDetailPage::rebuildTagPool()
{
    if (!m_poolLayout)
        return;
    clearLayoutItems(m_poolLayout);
    if (!m_book)
        return;

    m_poolTitleLabel->setText(m_book->type == BookType::Novel
                                      ? QStringLiteral("小说常用标签")
                                      : QStringLiteral("漫画常用标签"));

    const QList<TagCatalog::Group> groups = TagCatalog::groupsFor(m_book->type);
    for (const TagCatalog::Group &group : groups) {
        auto *row = new QWidget(m_poolHost);
        auto *rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(0, 0, 0, 0);
        rowLay->setSpacing(10);

        auto *groupLabel = makeLabel(group.title, QStringLiteral("GroupLabel"), row);
        groupLabel->setFixedSize(76, 26);
        groupLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        rowLay->addWidget(groupLabel, 0, Qt::AlignTop);

        auto *chipsHost = new QWidget(row);
        auto *flow = new FlowLayout(chipsHost, 6, 6);
        flow->setContentsMargins(0, 0, 0, 0);
        for (const QString &tagName : group.tags) {
            auto *chip = new QPushButton(tagName, chipsHost);
            chip->setObjectName(QStringLiteral("PoolChip"));
            chip->setCheckable(true);
            const bool attached = isTagAttached(tagName);
            chip->setChecked(attached);
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            chip->setToolTip(attached ? QStringLiteral("点击移除标签「%1」").arg(tagName)
                                      : QStringLiteral("点击添加标签「%1」").arg(tagName));
            connect(chip, &QPushButton::clicked, this, [this, tagName] { togglePoolTag(tagName); });
            flow->addWidget(chip);
        }
        rowLay->addWidget(chipsHost, 1);
        m_poolLayout->addWidget(row);
    }
    m_poolHost->updateGeometry();
    if (widget())
        widget()->updateGeometry();
}

void BookDetailPage::enterEditMode()
{
    if (!m_book)
        return;
    {
        const QSignalBlocker b1(m_titleEdit);
        const QSignalBlocker b2(m_authorEdit);
        const QSignalBlocker b3(m_descEdit);
        m_titleEdit->setText(m_book->title);
        m_authorEdit->setText(m_book->author);
        m_descEdit->setPlainText(m_book->description);
    }
    m_readView->hide();
    m_editBtn->hide();
    m_editView->show();
    m_titleEdit->setFocus(Qt::OtherFocusReason);
    m_titleEdit->selectAll();
}

void BookDetailPage::leaveEditMode()
{
    if (m_editView)
        m_editView->hide();
    if (m_readView)
        m_readView->show();
    if (m_editBtn)
        m_editBtn->show();
}

void BookDetailPage::saveChanges()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const QString title = m_titleEdit->text().trimmed();
    if (title.isEmpty()) {
        emit messageRequested(QStringLiteral("标题不能为空"));
        m_titleEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    const QString author = m_authorEdit->text().trimmed();
    const QString description = m_descEdit->toPlainText();

    Book updated = *m_book;
    updated.title = title;
    updated.author = author;
    updated.description = description;

    // 没有改动就直接退出编辑态，不白写一次 updated_at
    if (updated.title == m_book->title
            && updated.author == m_book->author
            && updated.description == m_book->description) {
        leaveEditMode();
        return;
    }

    QString error;
    if (!BookDao(*m_database).update(updated, &error)) {
        emit messageRequested(QStringLiteral("保存失败：%1").arg(error));
        return;
    }
    *m_book = updated;
    leaveEditMode();
    refreshHeader();
    emit bookChanged(m_bookId);
    emit messageRequested(QStringLiteral("已保存修改"));
}

void BookDetailPage::setFavoriteLevel(int level)
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const int target = qBound(0, level, 5);
    if (m_book->favoriteLevel == target)
        return;

    Book updated = *m_book;
    updated.favoriteLevel = target;
    QString error;
    if (!BookDao(*m_database).update(updated, &error)) {
        emit messageRequested(QStringLiteral("保存收藏评分失败：%1").arg(error));
        refreshStars();
        return;
    }
    m_book->favoriteLevel = target;
    m_hoverStar = 0;
    refreshStars();
    emit bookChanged(m_bookId);
    emit messageRequested(target > 0 ? QStringLiteral("已收藏并评分：%1 星").arg(target)
                                      : QStringLiteral("已清除收藏与评分"));
}

void BookDetailPage::togglePoolTag(const QString &name)
{
    for (const Tag &tag : m_tags) {
        if (tag.name.compare(name, Qt::CaseInsensitive) == 0) {
            removeTag(tag.id);
            return;
        }
    }
    addTagByName(name, QStringLiteral("genre"));
}

bool BookDetailPage::addTagByName(const QString &name, const QString &kind)
{
    if (!m_book || !m_database || !m_database->isOpen())
        return false;
    const QString clean = name.trimmed();
    if (clean.isEmpty())
        return false;
    if (isTagAttached(clean)) {
        emit messageRequested(QStringLiteral("已经有这个标签了"));
        return false;
    }

    OrganizationDao org(*m_database);
    QString error;
    const qint64 tagId = org.ensureTag(clean, kind, &error);
    if (tagId <= 0) {
        emit messageRequested(QStringLiteral("添加标签失败：%1").arg(error));
        return false;
    }
    if (!org.addTagToBook(m_bookId, tagId, &error)) {
        emit messageRequested(QStringLiteral("添加标签失败：%1").arg(error));
        return false;
    }
    refreshTags();
    emit bookChanged(m_bookId);
    emit messageRequested(QStringLiteral("已添加标签「%1」").arg(clean));
    return true;
}

void BookDetailPage::addCustomTag()
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    const QString name = m_tagEdit->text().trimmed();
    if (name.isEmpty()) {
        emit messageRequested(QStringLiteral("请输入标签名"));
        m_tagEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    if (isTagAttached(name)) {
        emit messageRequested(QStringLiteral("已经有这个标签了"));
        m_tagEdit->selectAll();
        m_tagEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    if (addTagByName(name, QStringLiteral("custom")))
        m_tagEdit->clear();
}

void BookDetailPage::removeTag(qint64 tagId)
{
    if (!m_book || !m_database || !m_database->isOpen())
        return;
    QString tagName;
    for (const Tag &tag : m_tags) {
        if (tag.id == tagId) {
            tagName = tag.name;
            break;
        }
    }
    QString error;
    if (!OrganizationDao(*m_database).removeTagFromBook(m_bookId, tagId, &error)) {
        if (!error.isEmpty()) {
            emit messageRequested(QStringLiteral("移除标签失败：%1").arg(error));
            return;
        }
    }
    refreshTags();
    emit bookChanged(m_bookId);
    emit messageRequested(tagName.isEmpty() ? QStringLiteral("已移除标签")
                                            : QStringLiteral("已移除标签「%1」").arg(tagName));
}

void BookDetailPage::revealInFolder()
{
    QString path;
    if (!m_files.isEmpty())
        path = QDir::cleanPath(m_files.first().path);
    if (path.isEmpty()) {
        emit messageRequested(QStringLiteral("没有可显示的本地文件"));
        return;
    }
    if (!QFileInfo::exists(path)) {
        emit messageRequested(QStringLiteral("文件不存在：%1").arg(QDir::toNativeSeparators(path)));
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
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).isDir() ? path
                                                                         : QFileInfo(path).absolutePath()));
#endif
}

bool BookDetailPage::eventFilter(QObject *watched, QEvent *event)
{
    const int index = m_starButtons.indexOf(qobject_cast<QToolButton *>(watched));
    if (index >= 0) {
        if (event->type() == QEvent::Enter) {
            m_hoverStar = index + 1;
            refreshStars();
        } else if (event->type() == QEvent::Leave) {
            if (m_hoverStar != 0) {
                m_hoverStar = 0;
                refreshStars();
            }
        }
    }
    return QScrollArea::eventFilter(watched, event);
}
