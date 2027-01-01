#include "SettingsPage.h"

#include "../FlowLayout.h"
#include "../HelpDialogs.h"
#include "../PaperDialog.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"
#include "../../app/AppSettings.h"
#include "../../app/LibraryPaths.h"
#include "../../data/Models.h"
#include "../../data/TagCatalog.h"
#include "../../import/ArchiveExtract.h"

#include <QAction>
#include <QButtonGroup>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include "../L10n.h"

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

/** 一排互斥胶囊（#Chip）；current 是当前选中的值，点哪个就回调哪个值 */
QWidget *makeChips(QWidget *parent, const QList<QPair<QString, QString>> &options, const QString &current,
                   const std::function<void(const QString &)> &onPick)
{
    auto *box = new QWidget(parent);
    auto *lay = new QHBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    auto *group = new QButtonGroup(box);
    group->setExclusive(true);
    for (const auto &op : options) {
        auto *chip = new QPushButton(op.second, box);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setChecked(current == op.first);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        chip->setFixedHeight(28);
        group->addButton(chip);
        lay->addWidget(chip);
        const QString value = op.first;
        QObject::connect(chip, &QPushButton::clicked, box, [onPick, value] { onPick(value); });
    }
    return box;
}

/** 纸白风格的按钮式下拉菜单（QPushButton#GhostBtn + 纸白圆角 QMenu），外观与同页其他按钮一致 */
QWidget *makeMenuSelect(QWidget *parent, const QList<QPair<QString, QString>> &options, const QString &current,
                        const std::function<void(const QString &)> &onPick)
{
    auto *btn = new QPushButton(parent);
    btn->setObjectName(QStringLiteral("GhostBtn"));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFocusPolicy(Qt::NoFocus);
    btn->setFixedHeight(28);
    btn->setMinimumWidth(120);
    QString initial = L10n::ui(QStringLiteral("请选择"));
    for (const auto &op : options) {
        if (op.first == current)
            initial = op.second;
    }
    btn->setText(initial + QStringLiteral("  ▾"));

    auto *menu = new QMenu(btn);
    Theme::polishMenu(menu);
    for (const auto &op : options) {
        QAction *act = menu->addAction(op.second);
        act->setCheckable(true);
        act->setChecked(op.first == current);
        const QString label = op.second;
        const QString value = op.first;
        QObject::connect(act, &QAction::triggered, btn, [btn, label, value, onPick] {
            btn->setText(label + QStringLiteral("  ▾"));
            onPick(value);
        });
    }
    QObject::connect(btn, &QPushButton::clicked, btn, [btn, menu] {
        menu->exec(btn->mapToGlobal(QPoint(0, btn->height() + 4)));
    });
    return btn;
}

/** 「− 数值 +」步进器（#GhostBtn 小方块 + #RowTitle 数值） */
QWidget *makeStepper(QWidget *parent, int value, int minV, int maxV, int step,
                     const std::function<QString(int)> &format, const std::function<void(int)> &onChange)
{
    auto *box = new QWidget(parent);
    auto *lay = new QHBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);
    auto *minus = new QPushButton(QStringLiteral("−"), box);
    auto *plus = new QPushButton(QStringLiteral("+"), box);
    for (QPushButton *b : {minus, plus}) {
        b->setObjectName(QStringLiteral("GhostBtn"));
        b->setFixedSize(28, 28);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
    }
    auto *val = new QLabel(format(value), box);
    val->setObjectName(QStringLiteral("RowTitle"));
    val->setAlignment(Qt::AlignCenter);
    val->setMinimumWidth(54);
    lay->addWidget(minus);
    lay->addWidget(val);
    lay->addWidget(plus);

    auto cur = std::make_shared<int>(value);
    minus->setEnabled(value > minV);
    plus->setEnabled(value < maxV);
    auto apply = [cur, minV, maxV, format, onChange, val, minus, plus](int next) {
        next = std::max(minV, std::min(maxV, next));
        if (next == *cur)
            return;
        *cur = next;
        val->setText(format(next));
        minus->setEnabled(next > minV);
        plus->setEnabled(next < maxV);
        onChange(next);
    };
    QObject::connect(minus, &QPushButton::clicked, box, [cur, apply, step] { apply(*cur - step); });
    QObject::connect(plus, &QPushButton::clicked, box, [cur, apply, step] { apply(*cur + step); });
    return box;
}

/** 找最接近当前值的档位；一个都对不上时返回最接近的那个（让胶囊总有一个选中） */
int nearestPresetIndex(const QList<int> &presets, int value)
{
    int best = 0;
    for (int i = 1; i < presets.size(); ++i) {
        if (std::abs(presets[i] - value) < std::abs(presets[best] - value))
            best = i;
    }
    return best;
}

struct SettingsCategory {
    const char *name;
    const char *desc;
    QStringList rows;
};

const QList<SettingsCategory> &categories()
{
    static const QList<SettingsCategory> list = {
        { "通用", "启动、窗口、语言、新手引导与书库位置。",
          { L10n::ui(QStringLiteral("简介页打开方式")), L10n::ui(QStringLiteral("启动时打开")),
            L10n::ui(QStringLiteral("窗口位置与大小记忆")), L10n::ui(QStringLiteral("界面语言")),
            L10n::ui(QStringLiteral("新手引导与快捷键")), L10n::ui(QStringLiteral("书库位置")) } },
        { "外观与主题", "纸白 / 暖纸 / 夜墨三套主题、强调色、高对比度与界面字号，修改后立即生效并自动记住。",
          { L10n::ui(QStringLiteral("主题模式")), L10n::ui(QStringLiteral("强调色")),
            L10n::ui(QStringLiteral("高对比度模式")), L10n::ui(QStringLiteral("界面字体与字号")) } },
        { "阅读", "漫画与小说共用的阅读偏好，小说排版也在这里。",
          { L10n::ui(QStringLiteral("默认阅读模式（单页 / 双页 / 卷轴）")), L10n::ui(QStringLiteral("漫画页间距")),
            L10n::ui(QStringLiteral("小说默认主题")), L10n::ui(QStringLiteral("小说字号")), L10n::ui(QStringLiteral("小说行距")),
            L10n::ui(QStringLiteral("预加载页数")), L10n::ui(QStringLiteral("历史记录保留条数")) } },
        { "标签", "从漫画 / 小说各自的标签大池里挑出固定小池；大池支持自定义分组与标签、可一键恢复默认；简介页「添加」与后续按标签筛选都复用这套目录。", {} },
        { "书架与分类", "书架展示、分类与封面规则（目前展示现状，可调项后续接入）。",
          { L10n::ui(QStringLiteral("封面提取规则")), L10n::ui(QStringLiteral("默认排序方式")), L10n::ui(QStringLiteral("网格 / 列表默认视图")) } },
        { "导入", "本地文件导入与格式相关的设置。",
          { L10n::ui(QStringLiteral("文件传输规则（移动 / 复制 / 链接）")), L10n::ui(QStringLiteral("ZIP 默认编码")),
            L10n::ui(QStringLiteral("压缩包格式支持")), L10n::ui(QStringLiteral("小说格式支持（TXT / EPUB，预留）")) } },
        { "隐私与高级", "隐私模式（隐藏封面与阅读历史）、应用密码（启动锁）、阅读窗口上限与重置。",
          { L10n::ui(QStringLiteral("同时打开的阅读窗口上限")), L10n::ui(QStringLiteral("隐私模式")), L10n::ui(QStringLiteral("应用密码")), L10n::ui(QStringLiteral("重置应用设置")) } },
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
    titleCol->addWidget(makeLabel(L10n::ui(QStringLiteral("设置")), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(L10n::ui(QStringLiteral("常用设置均已接入：通用 / 外观与主题 / 阅读 / 标签 / 书架 / 导入 / 隐私与高级")), QStringLiteral("PageSub"), canvas));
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
        auto *btn = new QPushButton(L10n::ui(QString::fromUtf8(cats[i].name)), navCard);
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

void SettingsPage::refreshCurrentCategory()
{
    showCategory(m_current);
}

void SettingsPage::showCategory(int index)
{
    const QList<SettingsCategory> &cats = categories();
    if (index < 0 || index >= cats.size())
        return;
    m_current = index;
    m_detailTitle->setText(L10n::ui(QString::fromUtf8(cats[index].name)));
    m_detailSub->setText(L10n::ui(QString::fromUtf8(cats[index].desc)));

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

    // 普通设置行统一结构：左侧「名称 + 说明」，右侧真实控件或状态胶囊，行尾一条分隔线
    auto addRow = [this](const QString &title, const QString &meta, QWidget *right,
                         const QString &pillText = QString()) {
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("SettingRow"));
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 13, 0, 13);
        rl->setSpacing(12);

        auto *left = new QVBoxLayout;
        left->setContentsMargins(0, 0, 0, 0);
        left->setSpacing(3);
        left->addWidget(makeLabel(title, QStringLiteral("RowTitle"), row));
        if (!meta.isEmpty()) {
            auto *metaLab = makeLabel(meta, QStringLiteral("RowMeta"), row);
            metaLab->setWordWrap(true); // 长说明自动换行，避免把整行撑宽导致右侧控件被裁掉
            left->addWidget(metaLab);
        }
        rl->addLayout(left, 1);

        if (right)
            rl->addWidget(right, 0, Qt::AlignVCenter);
        if (!pillText.isEmpty()) {
            auto *pill = makeLabel(pillText, QStringLiteral("Pill"), row);
            pill->setAlignment(Qt::AlignCenter);
            pill->setFixedHeight(22);
            pill->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            rl->addWidget(pill, 0, Qt::AlignVCenter);
        }
        m_rowsLayout->addWidget(row);

        auto *line = new QFrame;
        line->setObjectName(QStringLiteral("SettingLine"));
        line->setFixedHeight(1);
        m_rowsLayout->addWidget(line);
    };

    switch (index) {
    case 0: { // ---------- 通用 ----------
        // 简介页打开方式（先只实现「当前页」，弹窗 / 侧栏 禁用占位）
        {
            struct ModeDef { const char *value; const char *label; bool enabled; const char *tip; };
            const ModeDef modes[] = {
                { "page",    "当前页", true,  "点击卡片后在当前页面打开简介" },
                { "popup",   "弹窗",   false, "后续步骤实现" },
                { "sidebar", "侧栏",   false, "后续步骤实现" },
            };
            auto *chips = new QWidget(this);
            auto *chipLay = new QHBoxLayout(chips);
            chipLay->setContentsMargins(0, 0, 0, 0);
            chipLay->setSpacing(4);
            auto *group = new QButtonGroup(chips);
            group->setExclusive(true);
            const QString currentMode = m_settings ? m_settings->bookDetailMode()
                                                   : QStringLiteral("page");
            for (const ModeDef &def : modes) {
                auto *chip = new QPushButton(L10n::ui(QString::fromUtf8(def.label)), chips);
                chip->setObjectName(QStringLiteral("Chip"));
                chip->setCheckable(true);
                chip->setChecked(currentMode == QLatin1String(def.value));
                chip->setCursor(def.enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
                chip->setFocusPolicy(Qt::NoFocus);
                chip->setFixedHeight(28);
                chip->setToolTip(L10n::ui(QString::fromUtf8(def.tip)));
                if (!def.enabled)
                    chip->setEnabled(false);
                group->addButton(chip);
                chipLay->addWidget(chip);
                const QString value = QString::fromLatin1(def.value);
                connect(chip, &QPushButton::clicked, this, [this, value] {
                    if (m_settings)
                        m_settings->setBookDetailMode(value);
                });
            }
            addRow(L10n::ui(QStringLiteral("简介页打开方式")),
                   L10n::ui(QStringLiteral("点击书籍卡片后，简介在哪里展示（先实现「当前页」，弹窗 / 侧栏后续补）")), chips);
        }

        // 启动时打开
        {
            const QString cur = m_settings ? m_settings->startupPage() : QStringLiteral("reading");
            auto *chips = makeChips(this,
                { { QStringLiteral("reading"), L10n::ui(QStringLiteral("阅读页")) },
                  { QStringLiteral("shelf"),   L10n::ui(QStringLiteral("书架")) },
                  { QStringLiteral("last"),    L10n::ui(QStringLiteral("上次停留")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setStartupPage(v);
                });
            addRow(L10n::ui(QStringLiteral("启动时打开")),
                   L10n::ui(QStringLiteral("下次启动先显示哪个页面；「上次停留」会回到最后停过的主页面（简介页不算）")), chips);
        }

        addRow(L10n::ui(QStringLiteral("窗口位置与大小记忆")),
               L10n::ui(QStringLiteral("关闭时自动保存窗口位置、大小与最大化状态，下次启动恢复")), nullptr,
               L10n::ui(QStringLiteral("已开启")));
        {
            const QString curLang = m_settings ? m_settings->uiLanguage() : QStringLiteral("zh-Hans");
            auto *chips = makeChips(this,
                { { QStringLiteral("zh-Hans"), L10n::ui(QStringLiteral("简体中文")) },
                  { QStringLiteral("zh-Hant"), L10n::ui(QStringLiteral("繁體中文")) } },
                curLang, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setUiLanguage(v);
                });
            addRow(L10n::ui(QStringLiteral("界面语言")),
                   L10n::ui(QStringLiteral("切换后重启墨卷生效；界面文字在简体 / 繁体之间切换，书名、作者、标签等书籍内容保持原样")),
                   chips);
        }

        // 新手引导与快捷键一览（首次启动会自动出现引导，这里可随时重看）
        {
            auto *box = new QWidget(this);
            auto *bl = new QHBoxLayout(box);
            bl->setContentsMargins(0, 0, 0, 0);
            bl->setSpacing(8);
            auto makeBtn = [box](const QString &text, const QString &obj) {
                auto *b = new QPushButton(text, box);
                b->setObjectName(obj);
                b->setFixedHeight(28);
                b->setCursor(Qt::PointingHandCursor);
                b->setFocusPolicy(Qt::NoFocus);
                return b;
            };
            auto *guideBtn = makeBtn(L10n::ui(QStringLiteral("查看新手引导")), QStringLiteral("GhostBtn"));
            auto *shortcutBtn = makeBtn(L10n::ui(QStringLiteral("快捷键一览…")), QStringLiteral("GhostBtn"));
            connect(guideBtn, &QPushButton::clicked, this, [this] {
                HelpDialogs::showOnboarding(window(), m_settings);
            });
            connect(shortcutBtn, &QPushButton::clicked, this, [this] {
                HelpDialogs::showShortcutHelp(window());
            });
            bl->addWidget(guideBtn);
            bl->addWidget(shortcutBtn);
            addRow(L10n::ui(QStringLiteral("新手引导与快捷键")),
                   L10n::ui(QStringLiteral("重新查看四步上手向导，或随时打开全部快捷键一览（右上角菜单里也有入口）")),
                   box);
        }

        // 书库位置：显示当前生效位置，可更改（文件对话框自选目录）或恢复默认
        {
            auto *box = new QWidget(this);
            auto *bl = new QHBoxLayout(box);
            bl->setContentsMargins(0, 0, 0, 0);
            bl->setSpacing(8);
            auto *pathLab = new QLabel(box);
            pathLab->setObjectName(QStringLiteral("RowTitle"));
            auto *changeBtn = new QPushButton(L10n::ui(QStringLiteral("更改位置…")), box);
            changeBtn->setObjectName(QStringLiteral("GhostBtn"));
            changeBtn->setFixedHeight(28);
            changeBtn->setCursor(Qt::PointingHandCursor);
            changeBtn->setFocusPolicy(Qt::NoFocus);
            auto *resetBtn = new QPushButton(L10n::ui(QStringLiteral("恢复默认")), box);
            resetBtn->setObjectName(QStringLiteral("TextLinkBtn"));
            resetBtn->setFixedHeight(28);
            resetBtn->setCursor(Qt::PointingHandCursor);
            resetBtn->setFocusPolicy(Qt::NoFocus);
            bl->addWidget(pathLab);
            bl->addWidget(changeBtn);
            bl->addWidget(resetBtn);

            auto showPath = [this, pathLab] {
                const QString stored = m_settings ? m_settings->libraryRoot() : QString();
                const QString effective = stored.isEmpty() ? LibraryPaths::defaultRoot() : stored;
                const QString full = QDir::toNativeSeparators(QDir::cleanPath(effective));
                pathLab->setToolTip(full);
                pathLab->setText(pathLab->fontMetrics().elidedText(
                    (stored.isEmpty() ? L10n::ui(QStringLiteral("默认 · ")) : QString()) + full,
                    Qt::ElideMiddle, 230));
            };
            showPath();

            connect(changeBtn, &QPushButton::clicked, this, [this, showPath] {
                if (!m_settings)
                    return;
                const QString stored = m_settings->libraryRoot();
                const QString current = stored.isEmpty() ? LibraryPaths::defaultRoot() : stored;
                const QString dir = QFileDialog::getExistingDirectory(
                    this,
                    L10n::ui(QStringLiteral("选择书库位置（默认建议 %APPDATA%\\Mojuan\\MojuanReader，也可以选 F 盘等任意位置）")),
                    QDir::toNativeSeparators(current), QFileDialog::ShowDirsOnly);
                if (dir.isEmpty())
                    return;
                const QString clean = QDir::cleanPath(dir);
                if (clean == QDir::cleanPath(current))
                    return;
                if (!PaperDialog::confirm(
                        this, L10n::ui(QStringLiteral("更改书库位置")),
                        L10n::ui(QStringLiteral("书库位置将改为：\n%1")).arg(QDir::toNativeSeparators(clean)),
                        L10n::ui(QStringLiteral("重启软件后生效；原书库里的书、进度不会被删除或移动（要迁移请自行把原目录复制到新位置）。")),
                        L10n::ui(QStringLiteral("保存"))))
                    return;
                m_settings->setLibraryRoot(clean);
                showPath();
                PaperDialog::information(this, L10n::ui(QStringLiteral("已保存")),
                                         L10n::ui(QStringLiteral("书库位置已保存，重启软件后生效。")));
            });
            connect(resetBtn, &QPushButton::clicked, this, [this, showPath] {
                if (!m_settings)
                    return;
                if (m_settings->libraryRoot().isEmpty())
                    return;
                m_settings->setLibraryRoot(QString());
                showPath();
                PaperDialog::information(
                    this, L10n::ui(QStringLiteral("已恢复默认")),
                    L10n::ui(QStringLiteral("已恢复默认书库位置：\n%1\n重启软件后生效。"))
                        .arg(QDir::toNativeSeparators(QDir::cleanPath(LibraryPaths::defaultRoot()))));
            });

            addRow(L10n::ui(QStringLiteral("书库位置")),
                   L10n::ui(QStringLiteral("书库（数据库 / 封面 / 导入的文件）保存位置，与软件目录分离；更改后重启生效，原位置文件不会自动搬走")),
                   box);
        }
        break;
    }
    case 1: { // ---------- 外观与主题 ----------
        {
            const QString rawMode = m_settings ? m_settings->theme() : QStringLiteral("paper");
            QString curMode = QStringLiteral("paper");
            if (rawMode == QLatin1String("night") || rawMode == QLatin1String("dark"))
                curMode = QStringLiteral("night");
            else if (rawMode == QLatin1String("sepia") || rawMode == QLatin1String("warm"))
                curMode = QStringLiteral("sepia");
            auto *chips = makeChips(this,
                { { QStringLiteral("paper"), L10n::ui(QStringLiteral("纸白")) },
                  { QStringLiteral("sepia"), L10n::ui(QStringLiteral("暖纸")) },
                  { QStringLiteral("night"), L10n::ui(QStringLiteral("夜墨")) } },
                curMode, [this](const QString &v) {
                    if (m_settings) {
                        m_settings->setTheme(v);
                        // 色块 / 选中态内联样式按新主题重画（重建当前详情行，避免旧底色残留）
                        QTimer::singleShot(0, this, [this] {
                            if (m_current == 1)
                                showCategory(1);
                        });
                    }
                });
            addRow(L10n::ui(QStringLiteral("主题模式")),
                   L10n::ui(QStringLiteral("纸白：浅纸白底 + 墨色字；暖纸：米黄纸张观感；夜墨：深色底 + 浅暖文字。立即生效")),
                   chips);
        }
        {
            const bool cur = m_settings && m_settings->highContrast();
            auto *chips = makeChips(this,
                { { QStringLiteral("off"), L10n::ui(QStringLiteral("关闭")) },
                  { QStringLiteral("on"), L10n::ui(QStringLiteral("开启")) } },
                cur ? QStringLiteral("on") : QStringLiteral("off"), [this](const QString &v) {
                    if (!m_settings)
                        return;
                    m_settings->setHighContrast(v == QLatin1String("on"));
                    // 颜色变了，重建当前分类让色块 / 文字立即按新配色重画
                    QTimer::singleShot(0, this, [this] {
                        if (m_current == 1)
                            showCategory(1);
                    });
                });
            addRow(L10n::ui(QStringLiteral("高对比度模式")),
                   L10n::ui(QStringLiteral("纯白 / 纯黑高对比配色、加深边框与更醒目的焦点框，方便低视力或强光环境使用；可与纸白 / 暖纸 / 夜墨叠加")),
                   chips);
        }
        {
            auto *box = new QWidget(this);
            auto *lay = new QHBoxLayout(box);
            lay->setContentsMargins(0, 0, 0, 0);
            lay->setSpacing(7);
            const QColor current = m_settings ? m_settings->accentColor() : QColor(0x9a, 0x5f, 0x2f);
            struct AccentPreset { const char *hex; const char *name; };
            const AccentPreset presets[] = {
                { "#9a5f2f", "赭石棕" }, { "#3f6f6a", "青黛" }, { "#3d5a80", "沉蓝" },
                { "#8a4b3f", "绛陶" }, { "#5f6f3a", "苔绿" }, { "#7a5a82", "暮紫" },
            };
            auto swatches = std::make_shared<QList<QPushButton *>>();
            auto swatchHexes = std::make_shared<QStringList>();
            auto *nameLabel = makeLabel(QString(), QStringLiteral("RowMeta"), box);
            auto sync = [swatches, swatchHexes, nameLabel, presets](const QString &curHex) {
                for (int i = 0; i < swatches->size(); ++i) {
                    QPushButton *sw = swatches->at(i);
                    const bool on = swatchHexes->at(i).compare(curHex, Qt::CaseInsensitive) == 0;
                    const QColor c(swatchHexes->at(i));
                    const int lum = (c.red() * 299 + c.green() * 587 + c.blue() * 114) / 1000;
                    sw->setText(on ? QStringLiteral("✓") : QString());
                    const QString borderColor = on ? Theme::ink().name() : QStringLiteral("rgba(0,0,0,0.14)");
                    const QString textColor = lum > 150 ? QStringLiteral("#1c1a15") : QStringLiteral("#fffaf2");
                    const QString hoverColor = Theme::isDarkMode() ? QStringLiteral("rgba(255,250,242,0.85)")
                                                                   : QStringLiteral("rgba(0,0,0,0.42)");
                    sw->setStyleSheet(QStringLiteral(
                        "QPushButton { background: %1; border: %2 solid %3; border-radius: 14px;"
                        " color: %4; font-size: 15px; font-weight: 700; padding: 0; }"
                        "QPushButton:hover { border: 2px solid %5; }")
                        .arg(swatchHexes->at(i))
                        .arg(on ? QStringLiteral("2px") : QStringLiteral("1px"))
                        .arg(borderColor, textColor, hoverColor));
                }
                QString friendly;
                for (const AccentPreset &ap : presets) {
                    if (QString::fromLatin1(ap.hex).compare(curHex, Qt::CaseInsensitive) == 0)
                        friendly = L10n::ui(QString::fromUtf8(ap.name)) + QStringLiteral(" ");
                }
                nameLabel->setText(friendly + curHex.toLower());
            };
            for (const AccentPreset &ap : presets) {
                auto *sw = new QPushButton(box);
                sw->setFixedSize(28, 28);
                sw->setCursor(Qt::PointingHandCursor);
                sw->setFocusPolicy(Qt::NoFocus);
                sw->setToolTip(QStringLiteral("%1 %2").arg(L10n::ui(QString::fromUtf8(ap.name)), QString::fromLatin1(ap.hex)));
                const QString hex = QString::fromLatin1(ap.hex);
                connect(sw, &QPushButton::clicked, this, [this, hex, sync] {
                    if (!m_settings)
                        return;
                    m_settings->setAccentColor(QColor(hex));
                    sync(hex);
                });
                swatches->append(sw);
                swatchHexes->append(hex);
                lay->addWidget(sw);
            }
            auto *customBtn = new QPushButton(L10n::ui(QStringLiteral("自定义…")), box);
            customBtn->setObjectName(QStringLiteral("GhostBtn"));
            customBtn->setFixedHeight(28);
            customBtn->setCursor(Qt::PointingHandCursor);
            customBtn->setFocusPolicy(Qt::NoFocus);
            connect(customBtn, &QPushButton::clicked, this, [this, sync] {
                if (!m_settings)
                    return;
                const QString curHex = m_settings->accentColor().name(QColor::HexRgb);
                bool ok = false;
                QString txt = PaperDialog::getText(this, L10n::ui(QStringLiteral("自定义强调色")),
                                                   L10n::ui(QStringLiteral("输入 6 位十六进制颜色（例如 #3f6f6a）")),
                                                   &ok, curHex);
                if (!ok)
                    return;
                txt = txt.trimmed();
                if (!txt.startsWith(QLatin1Char('#')))
                    txt.prepend(QLatin1Char('#'));
                const QColor c(txt);
                const bool validHex = txt.size() == 7
                        && txt.at(1) != QLatin1Char('#') && c.isValid();
                if (!validHex) {
                    PaperDialog::information(this, L10n::ui(QStringLiteral("颜色格式不正确")),
                                             L10n::ui(QStringLiteral("请输入类似 #3f6f6a 的 6 位十六进制颜色值。")));
                    return;
                }
                m_settings->setAccentColor(c);
                sync(c.name(QColor::HexRgb));
            });
            lay->addWidget(customBtn);
            lay->addWidget(nameLabel);
            sync(current.name(QColor::HexRgb));
            addRow(L10n::ui(QStringLiteral("强调色")),
                   L10n::ui(QStringLiteral("用于主要按钮、选中态、进度与重点文字；可选预设或自定义十六进制颜色")),
                   box);
        }
        {
            const int cur = m_settings ? m_settings->uiFontSize() : 14;
            auto *stepper = makeStepper(this, cur, AppSettings::kMinUiFontSize,
                                        AppSettings::kMaxUiFontSize, 1,
                [](int v) { return QStringLiteral("%1 px").arg(v); },
                [this](int v) {
                    if (m_settings)
                        m_settings->setUiFontSize(v);
                });
            addRow(L10n::ui(QStringLiteral("界面字体与字号")),
                   L10n::ui(QStringLiteral("默认 Microsoft YaHei UI 14 px；10 ~ 28 px 按比例实时缩放整个界面文字")),
                   stepper);
        }
        break;
    }
    case 2: { // ---------- 阅读 ----------
        {
            const QString cur = m_settings ? m_settings->readingMode() : QStringLiteral("single");
            auto *chips = makeChips(this,
                { { QStringLiteral("single"), L10n::ui(QStringLiteral("单页")) },
                  { QStringLiteral("double"), L10n::ui(QStringLiteral("双页")) },
                  { QStringLiteral("scroll"), L10n::ui(QStringLiteral("卷轴")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setReadingMode(v);
                });
            addRow(L10n::ui(QStringLiteral("默认阅读模式")),
                   L10n::ui(QStringLiteral("新打开的漫画默认用这个模式；每本漫画仍会记住自己上次选过的模式")), chips);
        }
        {
            const QList<int> gaps = { 0, 8, 16, 24 };
            const QStringList labels = { L10n::ui(QStringLiteral("无")), QStringLiteral("8"), QStringLiteral("16"), QStringLiteral("24") };
            const int curInt = m_settings ? m_settings->comicPageGap() : 0;
            const int idx = nearestPresetIndex(gaps, curInt);
            QList<QPair<QString, QString>> opts;
            for (int i = 0; i < gaps.size(); ++i)
                opts.append({ QString::number(gaps[i]), labels[i] });
            auto *chips = makeChips(this, opts, QString::number(gaps[idx]), [this](const QString &v) {
                if (m_settings)
                    m_settings->setComicPageGap(v.toInt());
            });
            addRow(L10n::ui(QStringLiteral("漫画页间距")),
                   L10n::ui(QStringLiteral("双页中间的缝隙 / 卷轴页与页之间的间距（像素）")), chips);
        }
        {
            const QString cur = m_settings ? m_settings->novelTheme() : QStringLiteral("paper");
            auto *chips = makeChips(this,
                { { QStringLiteral("paper"), L10n::ui(QStringLiteral("纸白")) },
                  { QStringLiteral("sepia"), L10n::ui(QStringLiteral("暖黄")) },
                  { QStringLiteral("night"), L10n::ui(QStringLiteral("墨黑")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setNovelTheme(v);
                });
            addRow(L10n::ui(QStringLiteral("小说默认主题")),
                   L10n::ui(QStringLiteral("新打开的阅读窗口使用；在阅读窗口里改过会记住最近一次")), chips);
        }
        {
            const int cur = m_settings ? m_settings->novelFontSize() : 18;
            auto *stepper = makeStepper(this, cur, 12, 36, 2,
                [](int v) { return QStringLiteral("%1 px").arg(v); },
                [this](int v) {
                    if (m_settings)
                        m_settings->setNovelFontSize(v);
                });
            addRow(L10n::ui(QStringLiteral("小说字号")),
                   L10n::ui(QStringLiteral("12 ~ 36 px，每次 ±2；新打开的阅读窗口生效")), stepper);
        }
        {
            const double cur = m_settings ? m_settings->novelLineHeight() : 1.8;
            const double presets[] = { 1.4, 1.8, 2.2 };
            int best = 0;
            for (int i = 1; i < 3; ++i) {
                if (std::abs(presets[i] - cur) < std::abs(presets[best] - cur))
                    best = i;
            }
            auto *chips = makeChips(this,
                { { QStringLiteral("1.4"), L10n::ui(QStringLiteral("1.4 紧凑")) },
                  { QStringLiteral("1.8"), L10n::ui(QStringLiteral("1.8 适中")) },
                  { QStringLiteral("2.2"), L10n::ui(QStringLiteral("2.2 宽松")) } },
                QString::number(presets[best], 'f', 1), [this](const QString &v) {
                    if (m_settings)
                        m_settings->setNovelLineHeight(v.toDouble());
                });
            addRow(L10n::ui(QStringLiteral("小说行距")),
                   L10n::ui(QStringLiteral("正文行与行之间的距离，新打开的阅读窗口生效")), chips);
        }
        {
            const int cur = m_settings ? m_settings->preloadPages() : 3;
            auto *stepper = makeStepper(this, cur, 1, 20, 1,
                [](int v) { return L10n::ui(QStringLiteral("%1 页")).arg(v); },
                [this](int v) {
                    if (m_settings)
                        m_settings->setPreloadPages(v);
                });
            addRow(L10n::ui(QStringLiteral("预加载页数")),
                   L10n::ui(QStringLiteral("阅读窗口提前解码后面几页，越大翻页越稳但占内存")), stepper);
        }
        {
            const QList<int> presets = { 200, 500, 1000, 5000 };
            const int curInt = m_settings ? m_settings->historyLimit() : 1000;
            const int idx = nearestPresetIndex(presets, curInt);
            auto *chips = makeChips(this,
                { { QString::number(presets[0]), L10n::ui(QStringLiteral("200 条")) },
                  { QString::number(presets[1]), L10n::ui(QStringLiteral("500 条")) },
                  { QString::number(presets[2]), L10n::ui(QStringLiteral("1000 条")) },
                  { QString::number(presets[3]), L10n::ui(QStringLiteral("5000 条")) } },
                QString::number(presets[idx]), [this](const QString &v) {
                    if (m_settings)
                        m_settings->setHistoryLimit(v.toInt());
                });
            addRow(L10n::ui(QStringLiteral("历史记录保留条数")),
                   L10n::ui(QStringLiteral("超过后自动清理较早的阅读历史")), chips);
        }
        break;
    }
    case 4: { // ---------- 书架与分类 ----------
        {
            const QString cur = m_settings ? m_settings->coverExtractRule() : QStringLiteral("first");
            auto *chips = makeChips(this,
                { { QStringLiteral("first"), L10n::ui(QStringLiteral("首图")) },
                  { QStringLiteral("index"), L10n::ui(QStringLiteral("指定位置")) },
                  { QStringLiteral("manual"), L10n::ui(QStringLiteral("仅手动")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setCoverExtractRule(v);
                });
            addRow(L10n::ui(QStringLiteral("封面提取规则")),
                   L10n::ui(QStringLiteral("导入漫画时如何自动取封面：首图（第一页）/ 指定位置（第 N 张，超出页数取最后一页）/ 仅手动（导入后不改封面，到简介页手动换）")), chips);
        }
        {
            const int cur = m_settings ? m_settings->coverExtractIndex() : 1;
            auto *stepper = makeStepper(this, cur, 1, 999, 1,
                [](int v) { return L10n::ui(QStringLiteral("第 %1 张")).arg(v); },
                [this](int v) {
                    if (m_settings)
                        m_settings->setCoverExtractIndex(v);
                });
            addRow(L10n::ui(QStringLiteral("封面指定位置")),
                   L10n::ui(QStringLiteral("仅当「封面提取规则」为「指定位置」时生效；按页序从第 1 张开始数")), stepper);
        }
        {
            const QString cur = m_settings ? m_settings->shelfDefaultSort() : QStringLiteral("updated");
            auto *select = makeMenuSelect(this,
                { { QStringLiteral("updated"), L10n::ui(QStringLiteral("最近更新")) },
                  { QStringLiteral("created"), L10n::ui(QStringLiteral("最近添加")) },
                  { QStringLiteral("title"), L10n::ui(QStringLiteral("标题 A - Z")) },
                  { QStringLiteral("published"), L10n::ui(QStringLiteral("出版时间")) },
                  { QStringLiteral("favorite"), L10n::ui(QStringLiteral("收藏级别")) },
                  { QStringLiteral("lastread"), L10n::ui(QStringLiteral("最近阅读")) },
                  { QStringLiteral("readcount"), L10n::ui(QStringLiteral("阅读次数")) },
                  { QStringLiteral("filesize"), L10n::ui(QStringLiteral("文件大小")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setShelfDefaultSort(v);
                });
            addRow(L10n::ui(QStringLiteral("默认排序方式")),
                   L10n::ui(QStringLiteral("书架页工具栏「排序」也会写回这里，下次启动沿用；当前会话立即生效")), select);
        }
        {
            const QString cur = m_settings ? m_settings->shelfDefaultView() : QStringLiteral("grid");
            auto *chips = makeChips(this,
                { { QStringLiteral("grid"), L10n::ui(QStringLiteral("网格")) },
                  { QStringLiteral("list"), L10n::ui(QStringLiteral("列表")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setShelfDefaultView(v);
                });
            addRow(L10n::ui(QStringLiteral("网格 / 列表默认视图")),
                   L10n::ui(QStringLiteral("书架页工具栏切换后自动记住，下次启动沿用")), chips);
        }
        break;
    }
    case 5: { // ---------- 导入 ----------
        {
            const QString cur = m_settings ? m_settings->fileTransferRule() : QStringLiteral("copy");
            auto *chips = makeChips(this,
                { { QStringLiteral("copy"), L10n::ui(QStringLiteral("复制到书库")) },
                  { QStringLiteral("move"), L10n::ui(QStringLiteral("移动进书库")) },
                  { QStringLiteral("link"), L10n::ui(QStringLiteral("仅记录原路径")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setFileTransferRule(v);
                });
            addRow(L10n::ui(QStringLiteral("文件传输规则")),
                   L10n::ui(QStringLiteral("导入漫画压缩包 / 文件夹 / TXT 时怎么处理源文件：复制最安全；移动会删源文件；仅记录不搬文件（RAR / CBR / 7Z 或含嵌套包的压缩包会把解压后的页面复制进书库，并保留原压缩包）")), chips);
        }
        {
            const QString cur = m_settings ? m_settings->zipEncoding() : QStringLiteral("auto");
            auto *chips = makeChips(this,
                { { QStringLiteral("auto"), L10n::ui(QStringLiteral("自动")) },
                  { QStringLiteral("gbk"), QStringLiteral("GBK") },
                  { QStringLiteral("utf-8"), QStringLiteral("UTF-8") } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setZipEncoding(v);
                });
            addRow(L10n::ui(QStringLiteral("ZIP 默认编码")),
                   L10n::ui(QStringLiteral("压缩包内文件名乱码时手动指定（ZIP / CBZ 及嵌套 ZIP 解压用）；对之后的新导入生效")), chips);
        }
        {
            const QString cur = (!m_settings || m_settings->importAutoMetadata())
                    ? QStringLiteral("on") : QStringLiteral("off");
            auto *chips = makeChips(this,
                { { QStringLiteral("on"), L10n::ui(QStringLiteral("开启")) },
                  { QStringLiteral("off"), L10n::ui(QStringLiteral("关闭")) } },
                cur, [this](const QString &v) {
                    if (m_settings)
                        m_settings->setImportAutoMetadata(v == QLatin1String("on"));
                });
            addRow(L10n::ui(QStringLiteral("导入时按文件名自动补全元数据")),
                   L10n::ui(QStringLiteral("按 [作者] 书名 (年份)、书名 - 作者、作者：X 等常见文件名拆分标题 / 作者 / 出版年份，并去掉 [完结] / 卷号等噪声；只对之后新导入的书生效，已导入的可在书架「整理」里补全")), chips);
        }
        addRow(L10n::ui(QStringLiteral("压缩包格式支持")),
               L10n::ui(QStringLiteral("文件夹、ZIP / CBZ、RAR / CBR、7Z，支持展开嵌套压缩包（深度 3 层、最多 32 个）；7Z 用随软件内置的 7zr，RAR / CBR 用系统自带 tar，本机 7-Zip / WinRAR 作后备")),
               nullptr, ArchiveExtract::backendStatus());
        addRow(L10n::ui(QStringLiteral("小说格式支持")),
               L10n::ui(QStringLiteral("TXT 已支持（按章节标题自动分章）；EPUB 预留")),
               nullptr, L10n::ui(QStringLiteral("TXT · EPUB 预留")));
        break;
    }
    case 6: { // ---------- 隐私与高级 ----------
        {
            const int cur = m_settings ? m_settings->maxWindows() : 1;
            auto *stepper = makeStepper(this, cur, 1, 5, 1,
                [](int v) { return L10n::ui(QStringLiteral("%1 个")).arg(v); },
                [this](int v) {
                    if (m_settings)
                        m_settings->setMaxWindows(v);
                });
            addRow(L10n::ui(QStringLiteral("同时打开的阅读窗口上限")),
                   L10n::ui(QStringLiteral("超过上限时打开新书会先关掉最早开的阅读窗口（会记住阅读进度）")), stepper);
        }
        {
            const bool cur = m_settings && m_settings->privacyMode();
            auto *chips = makeChips(this,
                { { QStringLiteral("off"), L10n::ui(QStringLiteral("关闭")) },
                  { QStringLiteral("on"), L10n::ui(QStringLiteral("开启")) } },
                cur ? QStringLiteral("on") : QStringLiteral("off"), [this](const QString &v) {
                    if (m_settings)
                        m_settings->setPrivacyMode(v == QLatin1String("on"));
                });
            addRow(L10n::ui(QStringLiteral("隐私模式")),
                   L10n::ui(QStringLiteral("开启后书架 / 简介页 / 阅读页的封面改为带锁占位块，并隐藏阅读页的阅读历史；书库数据不变，可随时关闭")),
                   chips);
        }
        {
            const bool hasPw = m_settings && m_settings->hasAppPassword();
            auto *box = new QWidget(this);
            auto *lay = new QHBoxLayout(box);
            lay->setContentsMargins(0, 0, 0, 0);
            lay->setSpacing(8);
            auto *state = makeLabel(hasPw ? L10n::ui(QStringLiteral("已设置")) : L10n::ui(QStringLiteral("未设置")),
                                    QStringLiteral("Pill"), box);
            state->setAlignment(Qt::AlignCenter);
            state->setFixedHeight(22);
            lay->addWidget(state);
            auto makePwBtn = [box](const QString &text, const QString &obj) {
                auto *b = new QPushButton(text, box);
                b->setObjectName(obj);
                b->setFixedHeight(28);
                b->setCursor(Qt::PointingHandCursor);
                b->setFocusPolicy(Qt::NoFocus);
                return b;
            };
            auto verifyCurrent = [this]() -> bool {
                if (!m_settings || !m_settings->hasAppPassword())
                    return true;
                bool ok = false;
                const QString curPw = PaperDialog::getPassword(
                    this, L10n::ui(QStringLiteral("验证当前密码")),
                    L10n::ui(QStringLiteral("请输入当前应用密码以继续")), &ok, false);
                if (!ok)
                    return false;
                if (!m_settings->verifyAppPassword(curPw)) {
                    PaperDialog::information(this, L10n::ui(QStringLiteral("密码不正确")),
                                             L10n::ui(QStringLiteral("当前密码不正确，操作已取消。")));
                    return false;
                }
                return true;
            };
            if (!hasPw) {
                auto *setBtn = makePwBtn(L10n::ui(QStringLiteral("设置密码…")), QStringLiteral("GhostBtn"));
                connect(setBtn, &QPushButton::clicked, this, [this] {
                    if (!m_settings)
                        return;
                    bool ok = false;
                    const QString p1 = PaperDialog::getPassword(
                        this, L10n::ui(QStringLiteral("设置应用密码")),
                        L10n::ui(QStringLiteral("设置启动应用时需要输入的密码（至少 4 位）")), &ok, true);
                    if (!ok)
                        return;
                    if (p1.size() < 4) {
                        PaperDialog::information(this, L10n::ui(QStringLiteral("密码太短")),
                                                 L10n::ui(QStringLiteral("应用密码至少需要 4 个字符，请重新设置。")));
                        return;
                    }
                    m_settings->setAppPassword(p1);
                    showCategory(m_current);
                    PaperDialog::information(this, L10n::ui(QStringLiteral("已设置应用密码")),
                                             L10n::ui(QStringLiteral("应用密码已设置，下次启动墨卷时会先要求输入密码解锁。")));
                });
                lay->addWidget(setBtn);
            } else {
                auto *changeBtn = makePwBtn(L10n::ui(QStringLiteral("修改密码…")), QStringLiteral("GhostBtn"));
                auto *clearBtn = makePwBtn(L10n::ui(QStringLiteral("清除密码")), QStringLiteral("TextLinkBtn"));
                connect(changeBtn, &QPushButton::clicked, this, [this, verifyCurrent] {
                    if (!m_settings || !verifyCurrent())
                        return;
                    bool ok = false;
                    const QString p1 = PaperDialog::getPassword(
                        this, L10n::ui(QStringLiteral("设置新密码")),
                        L10n::ui(QStringLiteral("输入新的应用密码（至少 4 位）")), &ok, true);
                    if (!ok)
                        return;
                    if (p1.size() < 4) {
                        PaperDialog::information(this, L10n::ui(QStringLiteral("密码太短")),
                                                 L10n::ui(QStringLiteral("应用密码至少需要 4 个字符，请重新设置。")));
                        return;
                    }
                    m_settings->setAppPassword(p1);
                    showCategory(m_current);
                    PaperDialog::information(this, L10n::ui(QStringLiteral("已修改密码")),
                                             L10n::ui(QStringLiteral("应用密码已更新，下次启动请使用新密码。")));
                });
                connect(clearBtn, &QPushButton::clicked, this, [this, verifyCurrent] {
                    if (!m_settings || !verifyCurrent())
                        return;
                    if (!PaperDialog::confirm(this, L10n::ui(QStringLiteral("清除应用密码")),
                                              L10n::ui(QStringLiteral("清除后启动墨卷将不再要求输入密码。")),
                                              QString(), L10n::ui(QStringLiteral("清除")), true))
                        return;
                    m_settings->clearAppPassword();
                    showCategory(m_current);
                    PaperDialog::information(this, L10n::ui(QStringLiteral("已清除")),
                                             L10n::ui(QStringLiteral("应用密码已清除。")));
                });
                lay->addWidget(changeBtn);
                lay->addWidget(clearBtn);
            }
            addRow(L10n::ui(QStringLiteral("应用密码")),
                   L10n::ui(QStringLiteral("启动锁：只保存随机盐与多轮哈希，不保存明文；忘记密码无法找回，只能清除应用数据")),
                   box);
        }
        {
            auto *resetBtn = new QPushButton(L10n::ui(QStringLiteral("重置全部设置…")), this);
            resetBtn->setObjectName(QStringLiteral("DangerBtn"));
            resetBtn->setFixedHeight(28);
            resetBtn->setCursor(Qt::PointingHandCursor);
            resetBtn->setFocusPolicy(Qt::NoFocus);
            connect(resetBtn, &QPushButton::clicked, this, [this] {
                if (!m_settings)
                    return;
                if (!PaperDialog::confirm(
                        this, L10n::ui(QStringLiteral("重置全部设置")),
                        L10n::ui(QStringLiteral("将把应用设置恢复默认：阅读偏好、导入选项、书库位置、窗口位置记忆、标签小池等都会清空；")),
                        L10n::ui(QStringLiteral("书库里的书、阅读进度与历史不受影响。\n\n确定重置吗？")),
                        L10n::ui(QStringLiteral("重置")), true))
                    return;
                m_settings->resetAll();
                showCategory(m_current);
                PaperDialog::information(this, L10n::ui(QStringLiteral("已重置")),
                                         L10n::ui(QStringLiteral("应用设置已恢复默认，重启后全部生效。")));
            });
            addRow(L10n::ui(QStringLiteral("重置应用设置")),
                   L10n::ui(QStringLiteral("测试用：恢复全部偏好为默认值，不会删除书库里的书、进度和历史")), resetBtn);
        }
        break;
    }
    default:
        break;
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
    typeLeft->addWidget(makeLabel(L10n::ui(QStringLiteral("配置哪一类标签的小池")), QStringLiteral("RowTitle"), typeRow));
    typeLeft->addWidget(makeLabel(L10n::ui(QStringLiteral("漫画和小说各自维护一套固定小池，互不影响")),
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
        auto *chip = new QPushButton(L10n::ui(QString::fromUtf8(def.label)), typeChips);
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
    sumHead->addWidget(makeLabel(L10n::ui(QStringLiteral("固定标签小池")), QStringLiteral("SectionTitle"), summary));
    m_smallPoolCount = makeLabel(L10n::ui(QStringLiteral("已选 0 个")), QStringLiteral("Pill"), summary);
    m_smallPoolCount->setAlignment(Qt::AlignCenter);
    m_smallPoolCount->setFixedHeight(22);
    m_smallPoolCount->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    sumHead->addWidget(m_smallPoolCount);
    sumHead->addStretch(1);
    auto *resetBtn = new QPushButton(L10n::ui(QStringLiteral("恢复默认")), summary);
    resetBtn->setObjectName(QStringLiteral("GhostBtn"));
    resetBtn->setCursor(Qt::PointingHandCursor);
    resetBtn->setFocusPolicy(Qt::NoFocus);
    resetBtn->setFixedHeight(28);
    resetBtn->setToolTip(L10n::ui(QStringLiteral("恢复成内置的常用标签小池")));
    connect(resetBtn, &QPushButton::clicked, this, &SettingsPage::resetSmallPoolToDefault);
    sumHead->addWidget(resetBtn);
    sl->addLayout(sumHead);

    auto *sumHint = makeLabel(L10n::ui(QStringLiteral("简介页默认只显示这本书已有的标签；点「添加」时弹出的常用小池就是这里勾选的这些。")),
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
    bigTitleRow->addWidget(makeLabel(L10n::ui(QStringLiteral("标签大池")), QStringLiteral("SectionTitle"), bigHead));
    bigTitleRow->addStretch(1);
    auto *bigResetBtn = new QPushButton(L10n::ui(QStringLiteral("恢复默认")), bigHead);
    bigResetBtn->setObjectName(QStringLiteral("GhostBtn"));
    bigResetBtn->setCursor(Qt::PointingHandCursor);
    bigResetBtn->setFocusPolicy(Qt::NoFocus);
    bigResetBtn->setFixedHeight(28);
    bigResetBtn->setToolTip(L10n::ui(QStringLiteral("清空当前类型大池里的自定义分组与自定义标签，只保留内置标签")));
    connect(bigResetBtn, &QPushButton::clicked, this, &SettingsPage::resetBigPoolToDefault);
    bigTitleRow->addWidget(bigResetBtn);
    bhl->addLayout(bigTitleRow);

    auto *bigHint = makeLabel(L10n::ui(QStringLiteral("点选即可加入或移出固定小池；大池只用于配置与后续筛选，不会在简介页全部显示。自定义内容可用右上角「恢复默认」一键清空。")),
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
            chip->setToolTip(inPool ? L10n::ui(QStringLiteral("点击移出固定小池")) : L10n::ui(QStringLiteral("点击加入固定小池")));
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
            chip->setToolTip(inPool ? L10n::ui(QStringLiteral("点击移出固定小池")) : L10n::ui(QStringLiteral("点击加入固定小池")));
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
            removeBtn->setToolTip(L10n::ui(QStringLiteral("从大池删除自定义标签「%1」")).arg(tagName));
            connect(removeBtn, &QToolButton::clicked, this, [this, groupTitle = group.title, tagName] {
                removeCustomTag(groupTitle, tagName);
            });
            cwl->addWidget(removeBtn, 0, Qt::AlignVCenter);

            flow->addWidget(chipWrap);
            m_tagPoolButtons.insert(tagName, chip);
        }

        auto *addTagBtn = new QPushButton(L10n::ui(QStringLiteral("＋ 添加标签")), chipsHost);
        addTagBtn->setObjectName(QStringLiteral("CustomTagBtn"));
        addTagBtn->setCursor(Qt::PointingHandCursor);
        addTagBtn->setFocusPolicy(Qt::NoFocus);
        addTagBtn->setFixedHeight(26);
        addTagBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        addTagBtn->setToolTip(L10n::ui(QStringLiteral("往内置分组「%1」里追加一个自定义标签")).arg(group.title));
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
            edit->setPlaceholderText(L10n::ui(QStringLiteral("输入要追加到「%1」的自定义标签")).arg(group.title));
            edit->setMaxLength(20);
            edit->setFixedHeight(30);
            auto *okBtn = new QPushButton(L10n::ui(QStringLiteral("添加")), addRow);
            okBtn->setObjectName(QStringLiteral("GhostBtn"));
            okBtn->setCursor(Qt::PointingHandCursor);
            okBtn->setFocusPolicy(Qt::NoFocus);
            okBtn->setFixedHeight(30);
            auto *cancelBtn = new QPushButton(L10n::ui(QStringLiteral("取消")), addRow);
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
    chl->addWidget(makeLabel(L10n::ui(QStringLiteral("自定义分组与标签")), QStringLiteral("SectionTitle"), customHead));
    auto *customHint = makeLabel(
            L10n::ui(QStringLiteral("新建自己的分组，再往组里添加标签；自定义标签同样可以加入固定小池，简介页点「添加」时就能看到。")),
            QStringLiteral("RowMeta"), customHead);
    customHint->setWordWrap(true);
    chl->addWidget(customHint);
    m_rowsLayout->addWidget(customHead);

    if (customGroups.isEmpty()) {
        auto *emptyWrap = new QWidget;
        auto *ewl = new QVBoxLayout(emptyWrap);
        ewl->setContentsMargins(0, 4, 0, 4);
        ewl->addWidget(makeLabel(
                L10n::ui(QStringLiteral("还没有自定义分组。在下面输入分组名新建一个，再给分组添加标签。")),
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
            chip->setToolTip(inPool ? L10n::ui(QStringLiteral("点击移出固定小池")) : L10n::ui(QStringLiteral("点击加入固定小池")));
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
            removeBtn->setToolTip(L10n::ui(QStringLiteral("从大池删除自定义标签「%1」")).arg(tagName));
            connect(removeBtn, &QToolButton::clicked, this, [this, groupTitle = group.title, tagName] {
                removeCustomTag(groupTitle, tagName);
            });
            cwl->addWidget(removeBtn, 0, Qt::AlignVCenter);

            flow->addWidget(chipWrap);
            m_tagPoolButtons.insert(tagName, chip);
        }

        auto *addTagBtn = new QPushButton(L10n::ui(QStringLiteral("＋ 添加标签")), chipsHost);
        addTagBtn->setObjectName(QStringLiteral("CustomTagBtn"));
        addTagBtn->setCursor(Qt::PointingHandCursor);
        addTagBtn->setFocusPolicy(Qt::NoFocus);
        addTagBtn->setFixedHeight(26);
        addTagBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        addTagBtn->setToolTip(L10n::ui(QStringLiteral("往分组「%1」里添加一个自定义标签")).arg(group.title));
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
            edit->setPlaceholderText(L10n::ui(QStringLiteral("输入标签名，例如：想重看、朋友推荐")));
            edit->setMaxLength(20);
            edit->setFixedHeight(30);
            auto *okBtn = new QPushButton(L10n::ui(QStringLiteral("添加")), addRow);
            okBtn->setObjectName(QStringLiteral("GhostBtn"));
            okBtn->setCursor(Qt::PointingHandCursor);
            okBtn->setFocusPolicy(Qt::NoFocus);
            okBtn->setFixedHeight(30);
            auto *cancelBtn = new QPushButton(L10n::ui(QStringLiteral("取消")), addRow);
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

        auto *deleteBtn = new QPushButton(L10n::ui(QStringLiteral("删除分组")), row);
        deleteBtn->setObjectName(QStringLiteral("GhostBtn"));
        deleteBtn->setCursor(Qt::PointingHandCursor);
        deleteBtn->setFocusPolicy(Qt::NoFocus);
        deleteBtn->setFixedHeight(26);
        deleteBtn->setToolTip(L10n::ui(QStringLiteral("删除自定义分组「%1」及组内全部自定义标签（不影响内置大池）")).arg(group.title));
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
    ngl->addWidget(makeLabel(L10n::ui(QStringLiteral("新建自定义分组")), QStringLiteral("FieldLabel"), newGroupRow));
    auto *ngInputRow = new QHBoxLayout;
    ngInputRow->setContentsMargins(0, 0, 0, 0);
    ngInputRow->setSpacing(8);
    m_newGroupEdit = new QLineEdit(newGroupRow);
    m_newGroupEdit->setObjectName(QStringLiteral("Field"));
    m_newGroupEdit->setPlaceholderText(L10n::ui(QStringLiteral("输入分组名，例如：我的收藏、想重看")));
    m_newGroupEdit->setMaxLength(12);
    m_newGroupEdit->setFixedHeight(32);
    auto *createGroupBtn = new QPushButton(L10n::ui(QStringLiteral("新建分组")), newGroupRow);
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
        m_smallPoolCount->setText(L10n::ui(QStringLiteral("已选 %1 个")).arg(pool.size()));

    if (m_smallPoolPreviewLayout && m_smallPoolPreviewHost) {
        clearLayoutItems(m_smallPoolPreviewLayout);
        if (pool.isEmpty()) {
            auto *empty = makeLabel(
                    L10n::ui(QStringLiteral("小池是空的：简介页点「添加」时只会看到自定义标签入口；从下面大池里选几个吧")),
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
                chip->setToolTip(L10n::ui(QStringLiteral("点击移出固定小池")));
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
            chip->setToolTip(inPool ? L10n::ui(QStringLiteral("点击移出固定小池")) : L10n::ui(QStringLiteral("点击加入固定小池")));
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
        showTagMessage(L10n::ui(QStringLiteral("请输入分组名")));
        m_newGroupEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    const BookType type = currentBookType();
    const QString typeName = type == BookType::Novel ? L10n::ui(QStringLiteral("小说")) : L10n::ui(QStringLiteral("漫画"));
    if (TagCatalog::isBuiltinGroup(type, title)) {
        showTagMessage(L10n::ui(QStringLiteral("%1内置大池里已经有「%2」分组了，换个名字吧")).arg(typeName, title));
        m_newGroupEdit->selectAll();
        m_newGroupEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    TagCatalog::Groups groups = currentCustomGroups();
    for (const TagCatalog::Group &group : groups) {
        if (group.title.compare(title, Qt::CaseInsensitive) == 0) {
            showTagMessage(L10n::ui(QStringLiteral("自定义分组「%1」已经存在")).arg(title));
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
        showTagMessage(L10n::ui(QStringLiteral("请输入标签名")));
        m_customTagEdit->setFocus(Qt::OtherFocusReason);
        return;
    }

    TagCatalog::Groups groups = currentCustomGroups();
    const QStringList all = TagCatalog::allTagsFor(currentBookType(), groups);
    if (all.contains(tag, Qt::CaseInsensitive)) {
        showTagMessage(L10n::ui(QStringLiteral("大池里已经有标签「%1」了，换个名字吧")).arg(tag));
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
        showTagMessage(L10n::ui(QStringLiteral("分组「%1」不存在，可能已经被删除")).arg(groupTitle));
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
