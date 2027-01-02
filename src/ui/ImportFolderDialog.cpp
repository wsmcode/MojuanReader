#include "ImportFolderDialog.h"

#include "Theme.h"
#include "L10n.h"

#include <QAbstractButton>
#include <QDir>
#include <QEnterEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

#include <algorithm>

namespace {

const QColor kInk(0x1c, 0x1a, 0x15);
const QColor kMuted(0x8c, 0x85, 0x78);
const QColor kAccent(0x9a, 0x5f, 0x2f);
const QColor kBorder(0xe1, 0xdc, 0xd0);
const QColor kPaper(0xff, 0xfd, 0xf8);

QColor alpha(const QColor &c, int a)
{
    QColor out = c;
    out.setAlpha(a);
    return out;
}

QString itemMeta(const FolderImportItem &item)
{
    QStringList parts;
    parts << item.format;
    if (item.unitCount > 0) {
        if (item.bookType == BookType::Novel)
            parts << L10n::ui(QStringLiteral("%1 章").arg(item.unitCount));
        else
            parts << L10n::ui(QStringLiteral("%1 页").arg(item.unitCount));
    } else if (!item.note.isEmpty()) {
        // 待解压压缩包没有页数，附注放下面统一处理
    }
    if (!item.note.isEmpty())
        parts << L10n::ui(item.note);
    if (!item.groupName.trimmed().isEmpty())
        parts << item.groupName.trimmed();
    return parts.join(QStringLiteral(" · "));
}

QString dialogStyleSheet()
{
    return PaperDialog::styleSheet() + QStringLiteral(R"QSS(
        QLabel#DialogSection { color: #1c1a15; font-size: 12px; font-weight: 600; }
        QPushButton#DialogLink {
            border: none; background: transparent; color: #9a5f2f;
            font-size: 12px; padding: 0 2px;
        }
        QPushButton#DialogLink:hover { color: #7a4823; }
        QPushButton#DialogLink:disabled { color: #c2b8a8; }
        QLabel#DialogDivider { color: #8c8578; font-size: 11px; }
    )QSS");
}

} // namespace

/** 带自绘圆角复选框的导入项行：整行可点，悬停 / 选中都有轻量底色 */
class ImportCheckRow : public QAbstractButton
{
public:
    explicit ImportCheckRow(const FolderImportItem &item, QWidget *parent = nullptr)
        : QAbstractButton(parent)
        , m_item(item)
    {
        setCheckable(true);
        setChecked(true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(36);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover, true);
        setToolTip(QDir::toNativeSeparators(item.path));
        connect(this, &QAbstractButton::toggled, this, [this] { update(); });
    }

    const FolderImportItem &item() const { return m_item; }
    QSize sizeHint() const override { return QSize(480, 36); }

protected:
    void enterEvent(QEnterEvent *event) override { update(); QAbstractButton::enterEvent(event); }
    void leaveEvent(QEvent *event) override { update(); QAbstractButton::leaveEvent(event); }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(alpha(kAccent, 14));
            p.drawRoundedRect(r, 7, 7);
        } else if (underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(alpha(kInk, 12));
            p.drawRoundedRect(r, 7, 7);
        }

        const QRectF box(10, (height() - 16.0) / 2.0, 16, 16);
        const QPainterPath boxPath = [&] {
            QPainterPath path;
            path.addRoundedRect(box, 4.5, 4.5);
            return path;
        }();
        if (isChecked()) {
            p.setPen(QPen(kAccent, 1.0));
            p.setBrush(kAccent);
            p.drawPath(boxPath);
            QPainterPath tick;
            tick.moveTo(box.left() + 4.0, box.center().y() + 0.4);
            tick.lineTo(box.center().x() - 0.6, box.bottom() - 4.2);
            tick.lineTo(box.right() - 3.6, box.top() + 4.2);
            p.setPen(QPen(QColor(0xff, 0xfa, 0xf2), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(tick);
        } else {
            p.setPen(QPen(alpha(kInk, 100), 1.0));
            p.setBrush(kPaper);
            p.drawPath(boxPath);
        }

        const QString meta = itemMeta(m_item);
        QFont metaFont = font();
        metaFont.setPixelSize(11);
        const QFontMetrics metaFm(metaFont);
        const int metaWidth = qMin(width() / 2, metaFm.horizontalAdvance(meta));
        p.setFont(metaFont);
        p.setPen(kMuted);
        const QRectF metaRect(width() - metaWidth - 12, 0, metaWidth, height());
        p.drawText(metaRect, Qt::AlignVCenter | Qt::AlignRight,
                   metaFm.elidedText(meta, Qt::ElideRight, metaWidth));

        QFont nameFont = font();
        nameFont.setPixelSize(12);
        p.setFont(nameFont);
        p.setPen(kInk);
        const int nameLeft = 36;
        const int nameRight = width() - metaWidth - 20;
        const int nameWidth = qMax(20, nameRight - nameLeft);
        const QFontMetrics nameFm(nameFont);
        const QRectF nameRect(nameLeft, 0, nameWidth, height());
        p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
                   nameFm.elidedText(m_item.displayName, Qt::ElideMiddle, nameWidth));
    }

private:
    FolderImportItem m_item;
};

/** 导入方式卡片：自绘单选圆点 + 标题 + 说明，不可用时整卡置灰并保留原因 */
class ImportModeCard : public QAbstractButton
{
public:
    explicit ImportModeCard(QWidget *parent = nullptr)
        : QAbstractButton(parent)
    {
        setCheckable(true);
        setAutoExclusive(true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(46);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover, true);
    }

    void setContent(const QString &title, const QString &desc)
    {
        m_title = title;
        m_desc = desc;
        setToolTip(desc);
        update();
    }

    QSize sizeHint() const override { return QSize(480, 46); }

protected:
    void enterEvent(QEnterEvent *event) override { update(); QAbstractButton::enterEvent(event); }
    void leaveEvent(QEvent *event) override { update(); QAbstractButton::leaveEvent(event); }
    void changeEvent(QEvent *event) override
    {
        if (event->type() == QEvent::EnabledChange) {
            setCursor(isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
        QAbstractButton::changeEvent(event);
    }

    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        QColor fill = kPaper;
        QColor border = kBorder;
        if (!isEnabled()) {
            fill = QColor(0xf6, 0xf3, 0xec);
            border = QColor(0xeb, 0xe6, 0xdc);
        } else if (isChecked()) {
            fill = QColor(0xf7, 0xec, 0xe0);
            border = QColor(0xb0, 0x8a, 0x62);
        } else if (underMouse()) {
            fill = QColor(0xf4, 0xee, 0xe3);
            border = QColor(0xd8, 0xd0, 0xc0);
        }
        p.setPen(QPen(border, 1.0));
        p.setBrush(fill);
        p.drawRoundedRect(r, 8, 8);

        const QRectF circle(14, (height() - 16.0) / 2.0, 16, 16);
        const bool on = isChecked() && isEnabled();
        if (on) {
            p.setPen(QPen(kAccent, 1.2));
            p.setBrush(kAccent);
            p.drawEllipse(circle);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0xff, 0xfa, 0xf2));
            p.drawEllipse(circle.center(), 3.4, 3.4);
        } else {
            p.setPen(QPen(isEnabled() ? alpha(kInk, 105) : alpha(kInk, 55), 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(circle);
        }

        QFont titleFont = font();
        titleFont.setPixelSize(12);
        titleFont.setBold(on);
        p.setFont(titleFont);
        p.setPen(isEnabled() ? kInk : QColor(0xaa, 0xa2, 0x93));
        const QFontMetrics titleFm(titleFont);
        const QRectF titleRect(40, 5, width() - 52, 17);
        p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                   titleFm.elidedText(m_title, Qt::ElideRight, int(titleRect.width())));

        QFont descFont = font();
        descFont.setPixelSize(11);
        p.setFont(descFont);
        p.setPen(isEnabled() ? kMuted : QColor(0xb3, 0xab, 0x9d));
        const QFontMetrics descFm(descFont);
        const QRectF descRect(40, 22, width() - 52, 16);
        p.drawText(descRect, Qt::AlignVCenter | Qt::AlignLeft,
                   descFm.elidedText(m_desc, Qt::ElideRight, int(descRect.width())));
    }

private:
    QString m_title;
    QString m_desc;
};

ImportFolderDialog::ImportFolderDialog(QWidget *parent, const FolderImportAnalysis &analysis)
    : PaperDialog(parent, L10n::ui(QStringLiteral("导入文件夹")))
    , m_analysis(analysis)
{
    setFixedWidth(620);
    Theme::setStyle(this, dialogStyleSheet());

    // ---------- 顶部：自动分析摘要 ----------
    m_summaryLabel = new QLabel(this);
    m_summaryLabel->setObjectName(QStringLiteral("DialogText"));
    m_summaryLabel->setWordWrap(true);
    bodyLayout()->addWidget(m_summaryLabel);

    m_skippedLabel = new QLabel(this);
    m_skippedLabel->setObjectName(QStringLiteral("DialogHint"));
    m_skippedLabel->setWordWrap(true);
    if (analysis.skippedCount > 0) {
        const QStringList shown = analysis.skippedNames.mid(0, 6);
        QString tip = shown.join(QStringLiteral("\n"));
        if (analysis.skippedNames.size() > shown.size())
            tip += L10n::ui(QStringLiteral("\n… 共 %1 项").arg(analysis.skippedCount));
        m_skippedLabel->setText(L10n::ui(QStringLiteral("另有 %1 项不支持或无法读取，已自动忽略（悬停查看）")).arg(analysis.skippedCount));
        m_skippedLabel->setToolTip(tip);
    } else {
        m_skippedLabel->hide();
    }
    bodyLayout()->addWidget(m_skippedLabel);

    // ---------- 识别项列表 ----------
    auto *listHead = new QHBoxLayout;
    listHead->setContentsMargins(0, 2, 0, 0);
    listHead->setSpacing(8);
    m_listHeader = new QLabel(this);
    m_listHeader->setObjectName(QStringLiteral("DialogSection"));
    listHead->addWidget(m_listHeader);
    listHead->addStretch(1);
    m_selectAllBtn = new QPushButton(L10n::ui(QStringLiteral("取消全选")), this);
    m_selectAllBtn->setObjectName(QStringLiteral("DialogLink"));
    m_selectAllBtn->setCursor(Qt::PointingHandCursor);
    m_selectAllBtn->setFocusPolicy(Qt::NoFocus);
    m_selectAllBtn->setFlat(true);
    m_selectAllBtn->setFixedHeight(22);
    listHead->addWidget(m_selectAllBtn);
    bodyLayout()->addLayout(listHead);

    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("DialogScroll"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFrameShape(QFrame::NoFrame);
    auto *listHost = new QWidget;
    listHost->setObjectName(QStringLiteral("DialogListHost"));
    auto *listLayout = new QVBoxLayout(listHost);
    listLayout->setContentsMargins(4, 4, 4, 4);
    listLayout->setSpacing(2);

    if (analysis.items.isEmpty()) {
        auto *empty = new QLabel(L10n::ui(QStringLiteral("这里没有可导入的漫画或小说")), listHost);
        empty->setObjectName(QStringLiteral("DialogHint"));
        empty->setAlignment(Qt::AlignCenter);
        listLayout->addWidget(empty, 1);
    } else {
        for (const FolderImportItem &item : analysis.items) {
            auto *row = new ImportCheckRow(item, listHost);
            m_rows.append(row);
            listLayout->addWidget(row);
            connect(row, &QAbstractButton::toggled, this, [this] {
                if (!m_syncing)
                    updateSelectionState();
            });
        }
        listLayout->addStretch(1);
    }
    m_scroll->setWidget(listHost);
    const int visibleRows = qBound(2, int(analysis.items.size()), 6);
    m_scroll->setFixedHeight(visibleRows * 36 + 12);
    bodyLayout()->addWidget(m_scroll);

    // ---------- 导入方式 ----------
    auto *modeTitle = new QLabel(L10n::ui(QStringLiteral("导入方式")), this);
    modeTitle->setObjectName(QStringLiteral("DialogSection"));
    bodyLayout()->addWidget(modeTitle);

    auto *modeBox = new QWidget(this);
    auto *modeLayout = new QVBoxLayout(modeBox);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(6);

    m_episodesCard = new ImportModeCard(modeBox);
    m_groupCard = new ImportModeCard(modeBox);
    m_subfolderCard = new ImportModeCard(modeBox);
    m_singlesCard = new ImportModeCard(modeBox);
    modeLayout->addWidget(m_episodesCard);
    modeLayout->addWidget(m_groupCard);
    modeLayout->addWidget(m_subfolderCard);
    modeLayout->addWidget(m_singlesCard);
    bodyLayout()->addWidget(modeBox);

    connect(m_episodesCard, &QAbstractButton::clicked, this, [this] { setMode(FolderImportMode::Episodes); });
    connect(m_groupCard, &QAbstractButton::clicked, this, [this] { setMode(FolderImportMode::Group); });
    connect(m_subfolderCard, &QAbstractButton::clicked, this, [this] { setMode(FolderImportMode::SubfolderGroups); });
    connect(m_singlesCard, &QAbstractButton::clicked, this, [this] { setMode(FolderImportMode::Singles); });

    // ---------- 名称输入（仅合集 / 分组模式显示） ----------
    m_nameRow = new QWidget(this);
    auto *nameLayout = new QHBoxLayout(m_nameRow);
    nameLayout->setContentsMargins(0, 0, 0, 0);
    nameLayout->setSpacing(8);
    m_nameLabel = new QLabel(m_nameRow);
    m_nameLabel->setObjectName(QStringLiteral("DialogText"));
    m_nameEdit = new QLineEdit(m_nameRow);
    m_nameEdit->setText(m_analysis.rootName);
    m_nameEdit->setClearButtonEnabled(false);
    nameLayout->addWidget(m_nameLabel);
    nameLayout->addWidget(m_nameEdit, 1);
    bodyLayout()->addWidget(m_nameRow);
    connect(m_nameEdit, &QLineEdit::textChanged, this, [this] { updateSelectionState(); });
    connect(m_nameEdit, &QLineEdit::returnPressed, this, [this] { tryAccept(); });

    connect(m_selectAllBtn, &QPushButton::clicked, this, [this] {
        bool allChecked = true;
        for (ImportCheckRow *row : m_rows) {
            if (!row->isChecked()) {
                allChecked = false;
                break;
            }
        }
        selectAll(!allChecked);
    });

    // 默认方式：剧集命名规律 -> 分集；有子文件夹结构 -> 按子文件夹分组；否则批量单本
    m_syncing = true;
    updateSummaryHeader();
    updateSelectionState();
    m_syncing = false;
    setMode(recommendedMode());
    updateSelectionState();

    m_acceptBtn = addFooter(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("开始导入")), Primary);
    m_acceptBtn->disconnect();
    connect(m_acceptBtn, &QPushButton::clicked, this, [this] { tryAccept(); });
    updateSelectionState();
}

void ImportFolderDialog::updateSummaryHeader()
{
    const int comic = m_analysis.comicCount();
    const int novel = m_analysis.novelCount();
    QStringList parts;
    if (comic > 0) {
        parts << L10n::ui(QStringLiteral("%1 本漫画（%2 页）"))
                     .arg(comic)
                     .arg(m_analysis.totalComicPages());
    }
    if (novel > 0) {
        parts << L10n::ui(QStringLiteral("%1 本小说（%2 章）"))
                     .arg(novel)
                     .arg(m_analysis.totalNovelChapters());
    }
    if (parts.isEmpty()) {
        m_summaryLabel->setText(L10n::ui(QStringLiteral("在「%1」中没有识别到可导入的漫画或小说。"))
                                        .arg(m_analysis.rootName));
    } else {
        m_summaryLabel->setText(L10n::ui(QStringLiteral("已从「%1」自动识别出：%2。"))
                                        .arg(m_analysis.rootName, parts.join(L10n::ui(QStringLiteral("、")))));
    }
}

QList<FolderImportItem> ImportFolderDialog::selectedItems() const
{
    QList<FolderImportItem> out;
    for (ImportCheckRow *row : m_rows) {
        if (row->isChecked())
            out.append(row->item());
    }
    return out;
}

bool ImportFolderDialog::episodesAvailable(QString *reason) const
{
    const QList<FolderImportItem> sel = selectedItems();
    if (sel.size() < 2) {
        if (reason)
            *reason = L10n::ui(QStringLiteral("至少勾选 2 个漫画项目才能合并为分集"));
        return false;
    }
    for (const FolderImportItem &item : sel) {
        if (item.bookType != BookType::Comic) {
            if (reason)
                *reason = L10n::ui(QStringLiteral("分集导入只能包含漫画，不能混入小说"));
            return false;
        }
        if (!item.episodeCapable) {
            if (reason)
                *reason = L10n::ui(QStringLiteral("RAR / 7Z 或含嵌套压缩包的项暂不支持合并为分集"));
            return false;
        }
    }
    if (reason)
        reason->clear();
    return true;
}

bool ImportFolderDialog::subfoldersAvailable(QString *reason) const
{
    const QList<FolderImportItem> sel = selectedItems();
    if (sel.isEmpty()) {
        if (reason)
            *reason = L10n::ui(QStringLiteral("请先勾选要导入的项目"));
        return false;
    }
    for (const FolderImportItem &item : sel) {
        if (!item.groupName.trimmed().isEmpty()) {
            if (reason)
                reason->clear();
            return true;
        }
    }
    if (reason)
        *reason = L10n::ui(QStringLiteral("当前所选内容不在子文件夹里"));
    return false;
}

FolderImportMode ImportFolderDialog::recommendedMode() const
{
    if (episodesAvailable() && m_analysis.looksLikeEpisodeSeries())
        return FolderImportMode::Episodes;
    const QList<FolderImportItem> sel = selectedItems();
    if (sel.size() >= 2 && subfoldersAvailable())
        return FolderImportMode::SubfolderGroups;
    return FolderImportMode::Singles;
}

void ImportFolderDialog::selectAll(bool checked)
{
    m_syncing = true;
    for (ImportCheckRow *row : m_rows)
        row->setChecked(checked);
    m_syncing = false;
    updateSelectionState();
}

void ImportFolderDialog::setMode(FolderImportMode mode)
{
    m_mode = mode;
    m_syncing = true;
    m_episodesCard->setChecked(mode == FolderImportMode::Episodes);
    m_groupCard->setChecked(mode == FolderImportMode::Group);
    m_subfolderCard->setChecked(mode == FolderImportMode::SubfolderGroups);
    m_singlesCard->setChecked(mode == FolderImportMode::Singles);
    m_syncing = false;
    updateNameRow();
    updateSelectionState();
}

void ImportFolderDialog::updateNameRow()
{
    const bool needName = m_mode == FolderImportMode::Episodes || m_mode == FolderImportMode::Group;
    m_nameRow->setVisible(needName);
    if (needName) {
        m_nameLabel->setText(m_mode == FolderImportMode::Episodes
                                     ? L10n::ui(QStringLiteral("合集名称："))
                                     : L10n::ui(QStringLiteral("分组名称：")));
    }
    if (isVisible())
        adjustSize();
}

void ImportFolderDialog::updateSelectionState()
{
    if (m_syncing)
        return;
    const QList<FolderImportItem> sel = selectedItems();
    const int total = int(m_rows.size());
    const int chosen = int(sel.size());

    m_listHeader->setText(L10n::ui(QStringLiteral("识别到的内容（已选 %1 / %2）"))
                                  .arg(chosen).arg(total));
    if (m_rows.isEmpty()) {
        m_listHeader->setText(L10n::ui(QStringLiteral("识别到的内容")));
        m_selectAllBtn->setVisible(false);
    } else {
        bool allChecked = chosen == total;
        m_selectAllBtn->setText(allChecked ? L10n::ui(QStringLiteral("取消全选"))
                                           : L10n::ui(QStringLiteral("全选")));
    }

    const bool haveAny = chosen > 0;
    int comicPages = 0;
    for (const FolderImportItem &item : sel) {
        if (item.bookType == BookType::Comic)
            comicPages += item.unitCount;
    }

    QString epReason;
    const bool epOk = episodesAvailable(&epReason);
    m_episodesCard->setEnabled(epOk);
    if (epOk) {
        m_episodesCard->setContent(
                L10n::ui(QStringLiteral("分集导入")),
                L10n::ui(QStringLiteral("合并为一本漫画：%1 集 · 共 %2 页（按当前顺序排列）"))
                        .arg(chosen).arg(comicPages));
    } else {
        m_episodesCard->setContent(L10n::ui(QStringLiteral("分集导入")), epReason);
    }

    m_groupCard->setEnabled(haveAny);
    m_groupCard->setContent(
            L10n::ui(QStringLiteral("归入同一分组")),
            haveAny ? L10n::ui(QStringLiteral("每项导入为独立书籍，统一归入同一个书架分组"))
                    : L10n::ui(QStringLiteral("请先勾选要导入的项目")));

    QString subReason;
    const bool subOk = subfoldersAvailable(&subReason);
    m_subfolderCard->setEnabled(subOk);
    if (subOk) {
        QSet<QString> groups;
        for (const FolderImportItem &item : sel) {
            if (!item.groupName.trimmed().isEmpty())
                groups.insert(item.groupName.trimmed());
        }
        m_subfolderCard->setContent(
                L10n::ui(QStringLiteral("按子文件夹分组")),
                L10n::ui(QStringLiteral("按子文件夹建立 %1 个分组；根目录下的项目作为独立单本")).arg(groups.size()));
    } else {
        m_subfolderCard->setContent(L10n::ui(QStringLiteral("按子文件夹分组")), subReason);
    }

    m_singlesCard->setEnabled(haveAny);
    m_singlesCard->setContent(
            L10n::ui(QStringLiteral("批量作为单本导入")),
            haveAny ? L10n::ui(QStringLiteral("每个项目各自成为独立书籍，不建立分组"))
                    : L10n::ui(QStringLiteral("请先勾选要导入的项目")));

    // 当前选中的方式不再可用时，自动退回到对当前选择最合适的可用方式
    const bool currentAvailable =
            (m_mode == FolderImportMode::Episodes && epOk)
            || (m_mode == FolderImportMode::Group && haveAny)
            || (m_mode == FolderImportMode::SubfolderGroups && subOk)
            || (m_mode == FolderImportMode::Singles && haveAny);
    if (!currentAvailable) {
        m_mode = recommendedMode();
        m_syncing = true;
        m_episodesCard->setChecked(m_mode == FolderImportMode::Episodes);
        m_groupCard->setChecked(m_mode == FolderImportMode::Group);
        m_subfolderCard->setChecked(m_mode == FolderImportMode::SubfolderGroups);
        m_singlesCard->setChecked(m_mode == FolderImportMode::Singles);
        m_syncing = false;
        updateNameRow();
    }

    const bool needName = m_mode == FolderImportMode::Episodes || m_mode == FolderImportMode::Group;
    const bool nameOk = !needName || !m_nameEdit->text().trimmed().isEmpty();
    if (m_acceptBtn)
        m_acceptBtn->setEnabled(haveAny && nameOk);
}

void ImportFolderDialog::tryAccept()
{
    const QList<FolderImportItem> sel = selectedItems();
    if (sel.isEmpty())
        return;
    const bool needName = m_mode == FolderImportMode::Episodes || m_mode == FolderImportMode::Group;
    const QString name = m_nameEdit->text().trimmed();
    if (needName && name.isEmpty()) {
        m_nameEdit->setFocus();
        m_nameEdit->selectAll();
        return;
    }

    m_plan.mode = m_mode;
    m_plan.name = needName ? name : m_analysis.rootName;
    m_plan.items = sel;
    QDialog::accept();
}

bool ImportFolderDialog::getPlan(QWidget *parent, const FolderImportAnalysis &analysis,
                                 FolderImportPlan *planOut)
{
    ImportFolderDialog dialog(parent, analysis);
    if (dialog.exec() != QDialog::Accepted || !planOut)
        return false;
    *planOut = dialog.plan();
    return !planOut->items.isEmpty();
}
