#include "SettingsPage.h"

#include "../FlowLayout.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"
#include "../../app/AppSettings.h"
#include "../../data/Models.h"
#include "../../data/TagCatalog.h"

#include <QButtonGroup>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QList>
#include <QPushButton>
#include <QScrollBar>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kTagCategoryIndex = 3;   // 左侧分类：通用 / 外观与主题 / 阅读 / 标签 / ...

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(objectName);
    return l;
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

struct SettingsCategory {
    const char *name;
    const char *desc;
    QStringList rows;
};

const QList<SettingsCategory> &categories()
{
    static const QList<SettingsCategory> list = {
        { "通用", "启动、窗口与语言相关的基础选项。",
          { QStringLiteral("简介页打开方式"), QStringLiteral("启动时打开"),
            QStringLiteral("窗口位置与大小记忆"), QStringLiteral("界面语言") } },
        { "外观与主题", "纸白底色 + 赭石棕强调色的主题体系。",
          { QStringLiteral("主题模式"), QStringLiteral("强调色（赭石棕）"), QStringLiteral("界面字体与字号") } },
        { "阅读", "漫画与小说共用的阅读偏好，小说排版也在这里。",
          { QStringLiteral("默认阅读模式（单页 / 双页 / 卷轴）"), QStringLiteral("小说字号与行距"),
            QStringLiteral("预加载页数与缓存上限") } },
        { "标签", "从漫画 / 小说各自的标签大池里挑出固定小池；大池支持自定义分组与标签、可一键恢复默认；简介页「添加」与后续按标签筛选都复用这套目录。", {} },
        { "书架与分类", "书架展示、分类与封面规则。",
          { QStringLiteral("封面提取规则"), QStringLiteral("默认排序方式"), QStringLiteral("网格 / 列表默认视图") } },
        { "导入", "本地文件导入与格式相关的设置。",
          { QStringLiteral("文件传输规则（移动 / 复制 / 链接）"), QStringLiteral("ZIP 默认编码"),
            QStringLiteral("小说格式支持（TXT / EPUB，预留）") } },
        { "隐私与高级", "隐私模式、开发者工具与底层参数。",
          { QStringLiteral("隐私模式"), QStringLiteral("开发者工具与日志"), QStringLiteral("内存与线程上限") } },
    };
    return list;
}

} // namespace

SettingsPage::SettingsPage(AppSettings *settings, QWidget *parent)
    : QScrollArea(parent)
    , m_settings(settings)
{
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 只让视口本身透明；裸 background 规则会级联到所有子控件，把胶囊等背景色盖掉
    viewport()->setObjectName(QStringLiteral("PageViewport"));
    viewport()->setStyleSheet(QStringLiteral("#PageViewport { background: transparent; }"));

    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);

    auto *lay = new QVBoxLayout(canvas);
    lay->setContentsMargins(34, kContentTop, 34, 40);
    lay->setSpacing(16);

    // ---------- 页头 ----------
    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(QStringLiteral("设置"), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(QStringLiteral("标签大池（含自定义分组 / 标签）与固定小池已接入；其余选项在第 12 步逐项接入"),
                                  QStringLiteral("PageSub"), canvas));
    lay->addLayout(titleCol);

    // ---------- 左分类 + 右详情 ----------
    auto *body = new QHBoxLayout;
    body->setSpacing(16);

    auto *navCard = new QFrame(canvas);
    navCard->setObjectName(QStringLiteral("Card"));
    navCard->setFixedWidth(232);
    auto *navLay = new QVBoxLayout(navCard);
    navLay->setContentsMargins(10, 12, 10, 12);
    navLay->setSpacing(3);

    const QList<SettingsCategory> &cats = categories();
    for (int i = 0; i < cats.size(); ++i) {
        auto *btn = new QPushButton(QString::fromUtf8(cats[i].name), navCard);
        btn->setObjectName(QStringLiteral("SettingsNav"));
        btn->setCheckable(true);
        btn->setAutoExclusive(true);
        btn->setChecked(i == 0);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setFixedHeight(36);
        connect(btn, &QPushButton::clicked, this, [this, i] { showCategory(i); });
        navLay->addWidget(btn);
    }
    navLay->addStretch(1);
    body->addWidget(navCard, 0, Qt::AlignTop);

    auto *detailCard = new QFrame(canvas);
    detailCard->setObjectName(QStringLiteral("Card"));
    m_detailCard = detailCard;
    auto *detailLay = new QVBoxLayout(detailCard);
    detailLay->setContentsMargins(24, 22, 24, 22);
    detailLay->setSpacing(0);

    m_detailTitle = makeLabel(QString(), QStringLiteral("DetailTitle"), detailCard);
    detailLay->addWidget(m_detailTitle);
    detailLay->addSpacing(6);
    m_detailSub = makeLabel(QString(), QStringLiteral("CardMeta"), detailCard);
    m_detailSub->setWordWrap(true);
    detailLay->addWidget(m_detailSub);
    detailLay->addSpacing(18);

    m_rowsLayout = new QVBoxLayout;
    m_rowsLayout->setContentsMargins(0, 0, 0, 0);
    m_rowsLayout->setSpacing(0);
    detailLay->addLayout(m_rowsLayout);
    detailLay->addStretch(1);

    body->addWidget(detailCard, 1);
    lay->addLayout(body, 1);
    lay->addStretch(1);

    showCategory(0);
}

bool SettingsPage::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave) {
        auto *chip = qobject_cast<QPushButton *>(watched);
        if (chip && chip->objectName() == QLatin1String("PoolChip"))
            healChipEdge(chip);
    }
    return QScrollArea::eventFilter(watched, event);
}

void SettingsPage::healChipEdge(QWidget *chip)
{
    if (!m_detailCard || !chip)
        return;
    // 分层透明窗口 + 非整数缩放（本机 1.14583）下，胶囊 hover / 选中态局部重绘时，
    // 脏区右缘可能多清掉 1 个物理像素列而透出桌面。只把胶囊右缘那一条窄带
    // 交给不透明的详情卡片重画一次（面积很小），用卡片底色把那一列补回来。
    const QPoint right = chip->mapTo(m_detailCard, QPoint(chip->width(), 0));
    const QRect strip(right.x() - 2, right.y() - 2, 5, chip->height() + 4);
    m_detailCard->update(strip);
}

void SettingsPage::healPreviewRegion()
{
    if (!m_detailCard || !m_smallPoolPreviewHost)
        return;
    QTimer::singleShot(0, this, [this] {
        if (!m_detailCard || !m_smallPoolPreviewHost)
            return;
        const QRect r(m_smallPoolPreviewHost->mapTo(m_detailCard, QPoint(-6, -6)),
                      m_smallPoolPreviewHost->size() + QSize(12, 12));
        m_detailCard->update(r);
    });
}

void SettingsPage::showCategory(int index)
{
    const QList<SettingsCategory> &cats = categories();
    if (index < 0 || index >= cats.size())
        return;
    m_current = index;
    m_detailTitle->setText(QString::fromUtf8(cats[index].name));
    m_detailSub->setText(QString::fromUtf8(cats[index].desc));

    // 清空旧行（先 hide 再 deleteLater，避免销毁前还停留在原来的位置闪一下）
    while (QLayoutItem *item = m_rowsLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    // 旧标签页控件随 deleteLater 销毁，这里先把指针清掉，避免 refresh 时访问悬空对象
    m_tagPoolButtons.clear();
    m_smallPoolPreviewHost = nullptr;
    m_smallPoolPreviewLayout = nullptr;
    m_smallPoolCount = nullptr;
    m_tagMessage = nullptr;
    m_newGroupEdit = nullptr;
    m_customTagEdit = nullptr;
    if (index != kTagCategoryIndex)
        m_addingTagGroup.clear();

    if (index == kTagCategoryIndex) {
        buildTagPoolSettings();
        return;
    }

    // 重新生成普通设置行：已接入的选项放真实控件，其余仍是“待接入”占位
    for (int i = 0; i < cats[index].rows.size(); ++i) {
        const bool isDetailModeRow = (index == 0 && i == 0);
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("SettingRow"));
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 13, 0, 13);
        rl->setSpacing(12);

        if (isDetailModeRow) {
            // 左侧：选项名 + 一句说明
            auto *left = new QVBoxLayout;
            left->setContentsMargins(0, 0, 0, 0);
            left->setSpacing(3);
            left->addWidget(makeLabel(cats[index].rows[i], QStringLiteral("RowTitle"), row));
            left->addWidget(makeLabel(QStringLiteral("点击书籍卡片后，简介在哪里展示（先实现「当前页」）"),
                                      QStringLiteral("RowMeta"), row));
            rl->addLayout(left, 1);

            // 右侧：三选一胶囊。弹窗 / 侧栏 先禁用，等后续步骤实现
            auto *chips = new QWidget(row);
            auto *chipLay = new QHBoxLayout(chips);
            chipLay->setContentsMargins(0, 0, 0, 0);
            chipLay->setSpacing(4);
            struct ModeDef { const char *value; const char *label; bool enabled; };
            const ModeDef modes[] = {
                { "page",    "当前页", true  },
                { "popup",   "弹窗",   false },
                { "sidebar", "侧栏",   false },
            };
            auto *group = new QButtonGroup(chips);
            group->setExclusive(true);
            const QString currentMode = m_settings ? m_settings->bookDetailMode()
                                                   : QStringLiteral("page");
            for (const ModeDef &def : modes) {
                auto *chip = new QPushButton(QString::fromUtf8(def.label), chips);
                chip->setObjectName(QStringLiteral("Chip"));
                chip->setCheckable(true);
                chip->setChecked(currentMode == QLatin1String(def.value));
                chip->setCursor(def.enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
                chip->setFocusPolicy(Qt::NoFocus);
                chip->setFixedHeight(28);
                if (!def.enabled) {
                    chip->setEnabled(false);
                    chip->setToolTip(QStringLiteral("后续步骤实现"));
                } else {
                    chip->setToolTip(QStringLiteral("点击卡片后在当前页面打开简介"));
                }
                group->addButton(chip);
                chipLay->addWidget(chip);
                const QString value = QString::fromLatin1(def.value);
                connect(chip, &QPushButton::clicked, this, [this, value] {
                    if (m_settings)
                        m_settings->setBookDetailMode(value);
                });
            }
            rl->addWidget(chips, 0, Qt::AlignVCenter);
        } else {
            auto *name = makeLabel(cats[index].rows[i], QStringLiteral("RowTitle"), row);
            rl->addWidget(name, 1);

            auto *pill = makeLabel(QStringLiteral("待接入"), QStringLiteral("Pill"), row);
            pill->setAlignment(Qt::AlignCenter);
            pill->setFixedHeight(22);
            pill->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            rl->addWidget(pill, 0, Qt::AlignVCenter);
        }

        m_rowsLayout->addWidget(row);

        if (i + 1 < cats[index].rows.size()) {
            auto *line = new QFrame;
            line->setObjectName(QStringLiteral("SettingLine"));
            line->setFixedHeight(1);
            m_rowsLayout->addWidget(line);
        }
    }
}

// ======================= 标签：大池 + 固定小池配置 =======================

void SettingsPage::buildTagPoolSettings()
{
    const bool novel = (m_tagPoolKind == QLatin1String("novel"));
    const BookType type = novel ? BookType::Novel : BookType::Comic;

    auto addLine = [this] {
        auto *line = new QFrame;
        line->setObjectName(QStringLiteral("SettingLine"));
        line->setFixedHeight(1);
        m_rowsLayout->addWidget(line);
    };

    // ---- 1. 漫画 / 小说 类型切换 ----
    auto *typeRow = new QWidget;
    auto *trl = new QHBoxLayout(typeRow);
    trl->setContentsMargins(0, 2, 0, 14);
    trl->setSpacing(12);

    auto *typeLeft = new QVBoxLayout;
    typeLeft->setContentsMargins(0, 0, 0, 0);
    typeLeft->setSpacing(3);
    typeLeft->addWidget(makeLabel(QStringLiteral("配置哪一类标签的小池"), QStringLiteral("RowTitle"), typeRow));
    typeLeft->addWidget(makeLabel(QStringLiteral("漫画和小说各自维护一套固定小池，互不影响"),
                                  QStringLiteral("RowMeta"), typeRow));
    trl->addLayout(typeLeft, 1);

    auto *typeChips = new QWidget(typeRow);
    auto *tcl = new QHBoxLayout(typeChips);
    tcl->setContentsMargins(0, 0, 0, 0);
    tcl->setSpacing(4);
    auto *typeGroup = new QButtonGroup(typeChips);
    typeGroup->setExclusive(true);
    struct KindDef { const char *value; const char *label; };
    const KindDef kinds[] = { { "comic", "漫画标签" }, { "novel", "小说标签" } };
    for (const KindDef &def : kinds) {
        auto *chip = new QPushButton(QString::fromUtf8(def.label), typeChips);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setChecked(m_tagPoolKind == QLatin1String(def.value));
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setFixedHeight(28);
        typeGroup->addButton(chip);
        tcl->addWidget(chip);
        const QString value = QString::fromLatin1(def.value);
        connect(chip, &QPushButton::clicked, this, [this, value] {
            if (m_tagPoolKind == value)
                return;
            m_tagPoolKind = value;
            m_addingTagGroup.clear();
            reloadTagCategory();   // 切换类型后整块重建（旧控件 deleteLater，安全），保留滚动位置
        });
    }
    trl->addWidget(typeChips, 0, Qt::AlignVCenter);
    m_rowsLayout->addWidget(typeRow);
    addLine();

    // ---- 2. 固定小池摘要 + 预览 + 恢复默认 ----
    auto *summary = new QWidget;
    auto *sl = new QVBoxLayout(summary);
    sl->setContentsMargins(0, 14, 0, 14);
    sl->setSpacing(8);

    auto *sumHead = new QHBoxLayout;
    sumHead->setSpacing(8);
    sumHead->addWidget(makeLabel(QStringLiteral("固定标签小池"), QStringLiteral("SectionTitle"), summary));
    m_smallPoolCount = makeLabel(QStringLiteral("已选 0 个"), QStringLiteral("Pill"), summary);
    m_smallPoolCount->setAlignment(Qt::AlignCenter);
    m_smallPoolCount->setFixedHeight(22);
    m_smallPoolCount->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    sumHead->addWidget(m_smallPoolCount);
    sumHead->addStretch(1);
    auto *resetBtn = new QPushButton(QStringLiteral("恢复默认"), summary);
    resetBtn->setObjectName(QStringLiteral("GhostBtn"));
    resetBtn->setCursor(Qt::PointingHandCursor);
    resetBtn->setFocusPolicy(Qt::NoFocus);
    resetBtn->setFixedHeight(28);
    resetBtn->setToolTip(QStringLiteral("恢复成内置的常用标签小池"));
    connect(resetBtn, &QPushButton::clicked, this, &SettingsPage::resetSmallPoolToDefault);
    sumHead->addWidget(resetBtn);
    sl->addLayout(sumHead);

    auto *sumHint = makeLabel(QStringLiteral("简介页默认只显示这本书已有的标签；点「添加」时弹出的常用小池就是这里勾选的这些。"),
                              QStringLiteral("RowMeta"), summary);
    sumHint->setWordWrap(true);
    sl->addWidget(sumHint);

    m_smallPoolPreviewHost = new QWidget(summary);
    m_smallPoolPreviewHost->setMinimumHeight(26);
    m_smallPoolPreviewLayout = new FlowLayout(m_smallPoolPreviewHost, 6, 6);
    m_smallPoolPreviewLayout->setContentsMargins(0, 0, 0, 0);
    sl->addWidget(m_smallPoolPreviewHost);
    m_rowsLayout->addWidget(summary);
    addLine();

    // ---- 3. 标签大池（内置分组在前，自定义分组在后；点选胶囊即可加入 / 移出固定小池） ----
    auto *bigHead = new QWidget;
    auto *bhl = new QVBoxLayout(bigHead);
    bhl->setContentsMargins(0, 14, 0, 6);
    bhl->setSpacing(5);

    auto *bigTitleRow = new QHBoxLayout;
    bigTitleRow->setContentsMargins(0, 0, 0, 0);
    bigTitleRow->setSpacing(8);
    bigTitleRow->addWidget(makeLabel(QStringLiteral("标签大池"), QStringLiteral("SectionTitle"), bigHead));
    bigTitleRow->addStretch(1);
    auto *bigResetBtn = new QPushButton(QStringLiteral("恢复默认"), bigHead);
    bigResetBtn->setObjectName(QStringLiteral("GhostBtn"));
    bigResetBtn->setCursor(Qt::PointingHandCursor);
    bigResetBtn->setFocusPolicy(Qt::NoFocus);
    bigResetBtn->setFixedHeight(28);
    bigResetBtn->setToolTip(QStringLiteral("清空当前类型大池里的自定义分组与自定义标签，只保留内置标签"));
    connect(bigResetBtn, &QPushButton::clicked, this, &SettingsPage::resetBigPoolToDefault);
    bigTitleRow->addWidget(bigResetBtn);
    bhl->addLayout(bigTitleRow);

    auto *bigHint = makeLabel(QStringLiteral("点选即可加入或移出固定小池；大池只用于配置与后续筛选，不会在简介页全部显示。自定义内容可用右上角「恢复默认」一键清空。"),
                              QStringLiteral("RowMeta"), bigHead);
    bigHint->setWordWrap(true);
    bhl->addWidget(bigHint);
    m_rowsLayout->addWidget(bigHead);

    const QStringList selected = currentSmallPool();
    const TagCatalog::Groups builtin = TagCatalog::groupsFor(type);
    const TagCatalog::Groups customGroups = currentCustomGroups();
    for (const TagCatalog::Group &group : builtin) {
        auto *row = new QWidget;
        auto *rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(0, 5, 0, 5);
        rowLay->setSpacing(10);

        auto *groupLabel = makeLabel(group.title, QStringLiteral("GroupLabel"), row);
        groupLabel->setFixedSize(96, 26);
        groupLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        rowLay->addWidget(groupLabel, 0, Qt::AlignTop);

        auto *content = new QVBoxLayout;
        content->setContentsMargins(0, 0, 0, 0);
        content->setSpacing(6);

        auto *chipsHost = new QWidget(row);
        auto *flow = new FlowLayout(chipsHost, 6, 6);
        flow->setContentsMargins(0, 0, 0, 0);
        for (const QString &tagName : group.tags) {
            auto *chip = new QPushButton(tagName, chipsHost);
            chip->setObjectName(QStringLiteral("PoolChip"));
            chip->setCheckable(true);
            chip->setChecked(selected.contains(tagName));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            const bool inPool = selected.contains(tagName);
            chip->setToolTip(inPool ? QStringLiteral("点击移出固定小池") : QStringLiteral("点击加入固定小池"));
            chip->installEventFilter(this);
            connect(chip, &QPushButton::clicked, this, [this, tagName, chip](bool checked) {
                toggleSmallPoolTag(tagName, checked);
                healChipEdge(chip);
            });
            flow->addWidget(chip);
            m_tagPoolButtons.insert(tagName, chip);
        }

        // 往内置分组里追加过的自定义标签：也能勾选进小池，并带一个 × 可从大池删除
        QStringList extraTags;
        for (const TagCatalog::Group &cg : customGroups) {
            if (cg.title.compare(group.title, Qt::CaseInsensitive) == 0) {
                extraTags = cg.tags;
                break;
            }
        }
        for (const QString &tagName : extraTags) {
            auto *chipWrap = new QWidget(chipsHost);
            auto *cwl = new QHBoxLayout(chipWrap);
            cwl->setContentsMargins(0, 0, 0, 0);
            cwl->setSpacing(2);

            auto *chip = new QPushButton(tagName, chipWrap);
            chip->setObjectName(QStringLiteral("PoolChip"));
            chip->setCheckable(true);
            chip->setChecked(selected.contains(tagName));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            const bool inPool = selected.contains(tagName);
            chip->setToolTip(inPool ? QStringLiteral("点击移出固定小池") : QStringLiteral("点击加入固定小池"));
            chip->installEventFilter(this);
            connect(chip, &QPushButton::clicked, this, [this, tagName, chip](bool checked) {
                toggleSmallPoolTag(tagName, checked);
                healChipEdge(chip);
            });
            cwl->addWidget(chip);

            auto *removeBtn = new QToolButton(chipWrap);
            removeBtn->setObjectName(QStringLiteral("ChipRemoveBtn"));
            removeBtn->setText(QStringLiteral("×"));
            removeBtn->setCursor(Qt::PointingHandCursor);
            removeBtn->setFocusPolicy(Qt::NoFocus);
            removeBtn->setFixedSize(18, 18);
            removeBtn->setToolTip(QStringLiteral("从大池删除自定义标签「%1」").arg(tagName));
            connect(removeBtn, &QToolButton::clicked, this, [this, groupTitle = group.title, tagName] {
                removeCustomTag(groupTitle, tagName);
            });
            cwl->addWidget(removeBtn, 0, Qt::AlignVCenter);

            flow->addWidget(chipWrap);
            m_tagPoolButtons.insert(tagName, chip);
        }

        auto *addTagBtn = new QPushButton(QStringLiteral("＋ 添加标签"), chipsHost);
        addTagBtn->setObjectName(QStringLiteral("CustomTagBtn"));
        addTagBtn->setCursor(Qt::PointingHandCursor);
        addTagBtn->setFocusPolicy(Qt::NoFocus);
        addTagBtn->setFixedHeight(26);
        addTagBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        addTagBtn->setToolTip(QStringLiteral("往内置分组「%1」里追加一个自定义标签").arg(group.title));
        connect(addTagBtn, &QPushButton::clicked, this, [this, groupTitle = group.title] {
            beginAddCustomTag(groupTitle);
        });
        flow->addWidget(addTagBtn);
        content->addWidget(chipsHost);

        if (m_addingTagGroup.compare(group.title, Qt::CaseInsensitive) == 0) {
            auto *addRow = new QWidget(row);
            auto *arl = new QHBoxLayout(addRow);
            arl->setContentsMargins(0, 0, 0, 0);
            arl->setSpacing(6);
            auto *edit = new QLineEdit(addRow);
            edit->setObjectName(QStringLiteral("Field"));
            edit->setPlaceholderText(QStringLiteral("输入要追加到「%1」的自定义标签").arg(group.title));
            edit->setMaxLength(20);
            edit->setFixedHeight(30);
            auto *okBtn = new QPushButton(QStringLiteral("添加"), addRow);
            okBtn->setObjectName(QStringLiteral("GhostBtn"));
            okBtn->setCursor(Qt::PointingHandCursor);
            okBtn->setFocusPolicy(Qt::NoFocus);
            okBtn->setFixedHeight(30);
            auto *cancelBtn = new QPushButton(QStringLiteral("取消"), addRow);
            cancelBtn->setObjectName(QStringLiteral("GhostBtn"));
            cancelBtn->setCursor(Qt::PointingHandCursor);
            cancelBtn->setFocusPolicy(Qt::NoFocus);
            cancelBtn->setFixedHeight(30);
            arl->addWidget(edit, 1);
            arl->addWidget(okBtn);
            arl->addWidget(cancelBtn);
            m_customTagEdit = edit;
            connect(edit, &QLineEdit::returnPressed, this, [this, groupTitle = group.title] {
                commitAddCustomTag(groupTitle);
            });
            connect(okBtn, &QPushButton::clicked, this, [this, groupTitle = group.title] {
                commitAddCustomTag(groupTitle);
            });
            connect(cancelBtn, &QPushButton::clicked, this, &SettingsPage::cancelAddCustomTag);
            content->addWidget(addRow);
            QTimer::singleShot(0, edit, [edit] { edit->setFocus(Qt::OtherFocusReason); });
        }

        rowLay->addLayout(content, 1);
        m_rowsLayout->addWidget(row);
    }

    // ---- 4. 自定义分组与标签（属于标签大池的一部分，可勾入固定小池） ----
    addLine();

    auto *customHead = new QWidget;
    auto *chl = new QVBoxLayout(customHead);
    chl->setContentsMargins(0, 14, 0, 4);
    chl->setSpacing(3);
    chl->addWidget(makeLabel(QStringLiteral("自定义分组与标签"), QStringLiteral("SectionTitle"), customHead));
    auto *customHint = makeLabel(
            QStringLiteral("新建自己的分组，再往组里添加标签；自定义标签同样可以加入固定小池，简介页点「添加」时就能看到。"),
            QStringLiteral("RowMeta"), customHead);
    customHint->setWordWrap(true);
    chl->addWidget(customHint);
    m_rowsLayout->addWidget(customHead);

    if (customGroups.isEmpty()) {
        auto *emptyWrap = new QWidget;
        auto *ewl = new QVBoxLayout(emptyWrap);
        ewl->setContentsMargins(0, 4, 0, 4);
        ewl->addWidget(makeLabel(
                QStringLiteral("还没有自定义分组。在下面输入分组名新建一个，再给分组添加标签。"),
                QStringLiteral("SectionHint"), emptyWrap));
        m_rowsLayout->addWidget(emptyWrap);
    }

    for (const TagCatalog::Group &group : customGroups) {
        auto *row = new QWidget;
        auto *rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(0, 5, 0, 5);
        rowLay->setSpacing(10);

        auto *groupLabel = makeLabel(group.title, QStringLiteral("GroupLabel"), row);
        groupLabel->setFixedHeight(26);
        groupLabel->setMinimumWidth(96);
        groupLabel->setMaximumWidth(160);
        groupLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        groupLabel->setToolTip(group.title);
        rowLay->addWidget(groupLabel, 0, Qt::AlignTop);

        auto *content = new QVBoxLayout;
        content->setContentsMargins(0, 0, 0, 0);
        content->setSpacing(6);

        auto *chipsHost = new QWidget(row);
        auto *flow = new FlowLayout(chipsHost, 6, 6);
        flow->setContentsMargins(0, 0, 0, 0);
        for (const QString &tagName : group.tags) {
            auto *chipWrap = new QWidget(chipsHost);
            auto *cwl = new QHBoxLayout(chipWrap);
            cwl->setContentsMargins(0, 0, 0, 0);
            cwl->setSpacing(2);

            auto *chip = new QPushButton(tagName, chipWrap);
            chip->setObjectName(QStringLiteral("PoolChip"));
            chip->setCheckable(true);
            chip->setChecked(selected.contains(tagName));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setFocusPolicy(Qt::NoFocus);
            chip->setFixedHeight(26);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            const bool inPool = selected.contains(tagName);
            chip->setToolTip(inPool ? QStringLiteral("点击移出固定小池") : QStringLiteral("点击加入固定小池"));
            chip->installEventFilter(this);
            connect(chip, &QPushButton::clicked, this, [this, tagName, chip](bool checked) {
                toggleSmallPoolTag(tagName, checked);
                healChipEdge(chip);
            });
            cwl->addWidget(chip);

            auto *removeBtn = new QToolButton(chipWrap);
            removeBtn->setObjectName(QStringLiteral("ChipRemoveBtn"));
            removeBtn->setText(QStringLiteral("×"));
            removeBtn->setCursor(Qt::PointingHandCursor);
            removeBtn->setFocusPolicy(Qt::NoFocus);
            removeBtn->setFixedSize(18, 18);
            removeBtn->setToolTip(QStringLiteral("从大池删除自定义标签「%1」").arg(tagName));
            connect(removeBtn, &QToolButton::clicked, this, [this, groupTitle = group.title, tagName] {
                removeCustomTag(groupTitle, tagName);
            });
            cwl->addWidget(removeBtn, 0, Qt::AlignVCenter);

            flow->addWidget(chipWrap);
            m_tagPoolButtons.insert(tagName, chip);
        }

        auto *addTagBtn = new QPushButton(QStringLiteral("＋ 添加标签"), chipsHost);
        addTagBtn->setObjectName(QStringLiteral("CustomTagBtn"));
        addTagBtn->setCursor(Qt::PointingHandCursor);
        addTagBtn->setFocusPolicy(Qt::NoFocus);
        addTagBtn->setFixedHeight(26);
        addTagBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        addTagBtn->setToolTip(QStringLiteral("往分组「%1」里添加一个自定义标签").arg(group.title));
        connect(addTagBtn, &QPushButton::clicked, this, [this, groupTitle = group.title] {
            beginAddCustomTag(groupTitle);
        });
        flow->addWidget(addTagBtn);
        content->addWidget(chipsHost);

        if (m_addingTagGroup.compare(group.title, Qt::CaseInsensitive) == 0) {
            auto *addRow = new QWidget(row);
            auto *arl = new QHBoxLayout(addRow);
            arl->setContentsMargins(0, 0, 0, 0);
            arl->setSpacing(6);
            auto *edit = new QLineEdit(addRow);
            edit->setObjectName(QStringLiteral("Field"));
            edit->setPlaceholderText(QStringLiteral("输入标签名，例如：想重看、朋友推荐"));
            edit->setMaxLength(20);
            edit->setFixedHeight(30);
            auto *okBtn = new QPushButton(QStringLiteral("添加"), addRow);
            okBtn->setObjectName(QStringLiteral("GhostBtn"));
            okBtn->setCursor(Qt::PointingHandCursor);
            okBtn->setFocusPolicy(Qt::NoFocus);
            okBtn->setFixedHeight(30);
            auto *cancelBtn = new QPushButton(QStringLiteral("取消"), addRow);
            cancelBtn->setObjectName(QStringLiteral("GhostBtn"));
            cancelBtn->setCursor(Qt::PointingHandCursor);
            cancelBtn->setFocusPolicy(Qt::NoFocus);
            cancelBtn->setFixedHeight(30);
            arl->addWidget(edit, 1);
            arl->addWidget(okBtn);
            arl->addWidget(cancelBtn);
            m_customTagEdit = edit;
            connect(edit, &QLineEdit::returnPressed, this, [this, groupTitle = group.title] {
                commitAddCustomTag(groupTitle);
            });
            connect(okBtn, &QPushButton::clicked, this, [this, groupTitle = group.title] {
                commitAddCustomTag(groupTitle);
            });
            connect(cancelBtn, &QPushButton::clicked, this, &SettingsPage::cancelAddCustomTag);
            content->addWidget(addRow);
            QTimer::singleShot(0, edit, [edit] { edit->setFocus(Qt::OtherFocusReason); });
        }

        rowLay->addLayout(content, 1);

        auto *deleteBtn = new QPushButton(QStringLiteral("删除分组"), row);
        deleteBtn->setObjectName(QStringLiteral("GhostBtn"));
        deleteBtn->setCursor(Qt::PointingHandCursor);
        deleteBtn->setFocusPolicy(Qt::NoFocus);
        deleteBtn->setFixedHeight(26);
        deleteBtn->setToolTip(QStringLiteral("删除自定义分组「%1」及组内全部自定义标签（不影响内置大池）").arg(group.title));
        connect(deleteBtn, &QPushButton::clicked, this, [this, title = group.title] {
            deleteCustomGroup(title);
        });
        rowLay->addWidget(deleteBtn, 0, Qt::AlignTop);

        m_rowsLayout->addWidget(row);
    }

    // ---- 5. 新建自定义分组 + 行内提示 ----
    auto *newGroupRow = new QWidget;
    auto *ngl = new QVBoxLayout(newGroupRow);
    ngl->setContentsMargins(0, 12, 0, 4);
    ngl->setSpacing(6);
    ngl->addWidget(makeLabel(QStringLiteral("新建自定义分组"), QStringLiteral("FieldLabel"), newGroupRow));
    auto *ngInputRow = new QHBoxLayout;
    ngInputRow->setContentsMargins(0, 0, 0, 0);
    ngInputRow->setSpacing(8);
    m_newGroupEdit = new QLineEdit(newGroupRow);
    m_newGroupEdit->setObjectName(QStringLiteral("Field"));
    m_newGroupEdit->setPlaceholderText(QStringLiteral("输入分组名，例如：我的收藏、想重看"));
    m_newGroupEdit->setMaxLength(12);
    m_newGroupEdit->setFixedHeight(32);
    auto *createGroupBtn = new QPushButton(QStringLiteral("新建分组"), newGroupRow);
    createGroupBtn->setObjectName(QStringLiteral("GhostBtn"));
    createGroupBtn->setCursor(Qt::PointingHandCursor);
    createGroupBtn->setFocusPolicy(Qt::NoFocus);
    createGroupBtn->setFixedHeight(32);
    connect(m_newGroupEdit, &QLineEdit::returnPressed, this, &SettingsPage::createCustomGroup);
    connect(createGroupBtn, &QPushButton::clicked, this, &SettingsPage::createCustomGroup);
    ngInputRow->addWidget(m_newGroupEdit, 1);
    ngInputRow->addWidget(createGroupBtn);
    ngl->addLayout(ngInputRow);
    m_rowsLayout->addWidget(newGroupRow);

    m_tagMessage = makeLabel(QString(), QStringLiteral("TagMessage"), nullptr);
    m_tagMessage->setWordWrap(true);
    m_tagMessage->hide();
    m_rowsLayout->addWidget(m_tagMessage);

    refreshSmallPoolUi();
}

QStringList SettingsPage::currentSmallPool() const
{
    const bool novel = (m_tagPoolKind == QLatin1String("novel"));
    if (m_settings)
        return novel ? m_settings->novelTagPool() : m_settings->comicTagPool();
    return TagCatalog::defaultSmallPool(novel ? BookType::Novel : BookType::Comic);
}

void SettingsPage::setCurrentSmallPool(const QStringList &tags)
{
    if (!m_settings)
        return;
    if (m_tagPoolKind == QLatin1String("novel"))
        m_settings->setNovelTagPool(tags);
    else
        m_settings->setComicTagPool(tags);
}

void SettingsPage::toggleSmallPoolTag(const QString &name, bool checked)
{
    QStringList pool = currentSmallPool();
    if (checked) {
        if (!pool.contains(name))
            pool.append(name);
    } else {
        pool.removeAll(name);
    }
    setCurrentSmallPool(pool);
    refreshSmallPoolUi();
}

void SettingsPage::removeSmallPoolTag(const QString &name)
{
    QStringList pool = currentSmallPool();
    if (pool.removeAll(name) <= 0)
        return;
    setCurrentSmallPool(pool);
    refreshSmallPoolUi();
}

void SettingsPage::resetSmallPoolToDefault()
{
    const bool novel = (m_tagPoolKind == QLatin1String("novel"));
    setCurrentSmallPool(TagCatalog::defaultSmallPool(novel ? BookType::Novel : BookType::Comic));
    refreshSmallPoolUi();
}

void SettingsPage::refreshSmallPoolUi()
{
    const QStringList pool = currentSmallPool();
    if (m_smallPoolCount)
        m_smallPoolCount->setText(QStringLiteral("已选 %1 个").arg(pool.size()));

    if (m_smallPoolPreviewLayout && m_smallPoolPreviewHost) {
        clearLayoutItems(m_smallPoolPreviewLayout);
        if (pool.isEmpty()) {
            auto *empty = makeLabel(
                    QStringLiteral("小池是空的：简介页点「添加」时只会看到自定义标签入口；从下面大池里选几个吧"),
                    QStringLiteral("SectionHint"), m_smallPoolPreviewHost);
            m_smallPoolPreviewLayout->addWidget(empty);
        } else {
            for (const QString &tagName : pool) {
                auto *chip = new QPushButton(QStringLiteral("# %1   ×").arg(tagName), m_smallPoolPreviewHost);
                chip->setObjectName(QStringLiteral("TagChip"));
                chip->setCursor(Qt::PointingHandCursor);
                chip->setFocusPolicy(Qt::NoFocus);
                chip->setFixedHeight(26);
                chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
                chip->setToolTip(QStringLiteral("点击移出固定小池"));
                connect(chip, &QPushButton::clicked, this, [this, tagName] { removeSmallPoolTag(tagName); });
                m_smallPoolPreviewLayout->addWidget(chip);
            }
        }
        m_smallPoolPreviewHost->updateGeometry();
    }

    // 大池胶囊的选中态与当前小池保持一致
    for (auto it = m_tagPoolButtons.constBegin(); it != m_tagPoolButtons.constEnd(); ++it) {
        const bool inPool = pool.contains(it.key());
        if (QPushButton *chip = it.value()) {
            chip->setChecked(inPool);
            chip->setToolTip(inPool ? QStringLiteral("点击移出固定小池") : QStringLiteral("点击加入固定小池"));
        }
    }
    healPreviewRegion();
}

// ======================= 标签大池：自定义分组 / 标签 =======================

BookType SettingsPage::currentBookType() const
{
    return m_tagPoolKind == QLatin1String("novel") ? BookType::Novel : BookType::Comic;
}

TagCatalog::Groups SettingsPage::currentCustomGroups() const
{
    if (!m_settings)
        return {};
    return currentBookType() == BookType::Novel ? m_settings->novelCustomTagGroups()
                                                 : m_settings->comicCustomTagGroups();
}

void SettingsPage::setCurrentCustomGroups(const TagCatalog::Groups &groups)
{
    if (!m_settings)
        return;
    if (currentBookType() == BookType::Novel)
        m_settings->setNovelCustomTagGroups(groups);
    else
        m_settings->setComicCustomTagGroups(groups);
}

void SettingsPage::reloadTagCategory()
{
    const int pos = verticalScrollBar() ? verticalScrollBar()->value() : 0;
    showCategory(kTagCategoryIndex);
    QTimer::singleShot(0, this, [this, pos] {
        if (verticalScrollBar())
            verticalScrollBar()->setValue(pos);
    });
}

void SettingsPage::showTagMessage(const QString &text)
{
    if (!m_tagMessage)
        return;
    m_tagMessage->setText(text);
    m_tagMessage->setVisible(!text.isEmpty());
}

void SettingsPage::createCustomGroup()
{
    if (!m_settings || !m_newGroupEdit)
        return;
    const QString title = m_newGroupEdit->text().trimmed();
    if (title.isEmpty()) {
        showTagMessage(QStringLiteral("请输入分组名"));
        m_newGroupEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    const BookType type = currentBookType();
    const QString typeName = type == BookType::Novel ? QStringLiteral("小说") : QStringLiteral("漫画");
    if (TagCatalog::isBuiltinGroup(type, title)) {
        showTagMessage(QStringLiteral("%1内置大池里已经有「%2」分组了，换个名字吧").arg(typeName, title));
        m_newGroupEdit->selectAll();
        m_newGroupEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    TagCatalog::Groups groups = currentCustomGroups();
    for (const TagCatalog::Group &group : groups) {
        if (group.title.compare(title, Qt::CaseInsensitive) == 0) {
            showTagMessage(QStringLiteral("自定义分组「%1」已经存在").arg(title));
            m_newGroupEdit->selectAll();
            m_newGroupEdit->setFocus(Qt::OtherFocusReason);
            return;
        }
    }

    TagCatalog::Group group;
    group.title = title;
    group.custom = true;
    groups.append(group);
    setCurrentCustomGroups(groups);
    m_addingTagGroup = title;   // 新建后直接展开该组的「添加标签」输入行
    reloadTagCategory();
}

void SettingsPage::deleteCustomGroup(const QString &groupTitle)
{
    TagCatalog::Groups groups = currentCustomGroups();
    bool removed = false;
    for (int i = groups.size() - 1; i >= 0; --i) {
        if (groups.at(i).title.compare(groupTitle, Qt::CaseInsensitive) == 0) {
            groups.removeAt(i);
            removed = true;
        }
    }
    if (!removed)
        return;
    if (m_addingTagGroup.compare(groupTitle, Qt::CaseInsensitive) == 0)
        m_addingTagGroup.clear();
    setCurrentCustomGroups(groups);   // 小池里属于该组的自定义标签会同步被清理
    reloadTagCategory();
}

void SettingsPage::beginAddCustomTag(const QString &groupTitle)
{
    m_addingTagGroup = groupTitle;
    reloadTagCategory();
}

void SettingsPage::cancelAddCustomTag()
{
    m_addingTagGroup.clear();
    reloadTagCategory();
}

void SettingsPage::commitAddCustomTag(const QString &groupTitle)
{
    if (!m_settings || !m_customTagEdit)
        return;
    const QString tag = m_customTagEdit->text().trimmed();
    if (tag.isEmpty()) {
        showTagMessage(QStringLiteral("请输入标签名"));
        m_customTagEdit->setFocus(Qt::OtherFocusReason);
        return;
    }

    TagCatalog::Groups groups = currentCustomGroups();
    const QStringList all = TagCatalog::allTagsFor(currentBookType(), groups);
    if (all.contains(tag, Qt::CaseInsensitive)) {
        showTagMessage(QStringLiteral("大池里已经有标签「%1」了，换个名字吧").arg(tag));
        m_customTagEdit->selectAll();
        m_customTagEdit->setFocus(Qt::OtherFocusReason);
        return;
    }

    int target = -1;
    for (int i = 0; i < groups.size(); ++i) {
        if (groups.at(i).title.compare(groupTitle, Qt::CaseInsensitive) == 0) {
            target = i;
            break;
        }
    }
    // 内置分组此前没有自定义标签时，还不在自定义大池里：按内置分组名新建一条“追加标签”的记录
    if (target < 0 && TagCatalog::isBuiltinGroup(currentBookType(), groupTitle)) {
        TagCatalog::Group builtinOverlay;
        builtinOverlay.title = groupTitle;
        builtinOverlay.custom = true;
        groups.append(builtinOverlay);
        target = groups.size() - 1;
    }
    if (target < 0) {
        showTagMessage(QStringLiteral("分组「%1」不存在，可能已经被删除").arg(groupTitle));
        return;
    }

    groups[target].tags.append(tag);
    setCurrentCustomGroups(groups);
    m_addingTagGroup = groups.at(target).title;   // 保持输入行展开，方便连续添加
    reloadTagCategory();
}

void SettingsPage::removeCustomTag(const QString &groupTitle, const QString &tagName)
{
    TagCatalog::Groups groups = currentCustomGroups();
    bool removed = false;
    for (TagCatalog::Group &group : groups) {
        if (group.title.compare(groupTitle, Qt::CaseInsensitive) == 0) {
            removed = group.tags.removeAll(tagName) > 0;
            break;
        }
    }
    if (!removed)
        return;
    setCurrentCustomGroups(groups);
    reloadTagCategory();
}

void SettingsPage::resetBigPoolToDefault()
{
    if (!m_settings)
        return;
    m_addingTagGroup.clear();
    setCurrentCustomGroups({});   // 只清空当前类型大池的自定义内容；小池里的自定义标签同步剔除，内置标签不动
    reloadTagCategory();
}
