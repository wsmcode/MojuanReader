#include "ReadingPage.h"

#include "../CoverPlaceholder.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

// 顶部留白：标题栏 + 工具栏的高度，再空 20px，让第一屏内容正好落在工具栏下面
constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(objectName);
    return l;
}

// 一条“淡出的占位文字行”
QFrame *makeLine(QWidget *parent, int width, int height = 7)
{
    auto *line = new QFrame(parent);
    line->setObjectName(QStringLiteral("PlaceholderLine"));
    line->setFixedSize(width, height);
    return line;
}

QString typeBadgeObject(bool novel)
{
    return novel ? QStringLiteral("TypeBadge") : QStringLiteral("TypeBadgeMuted");
}

} // namespace

ReadingPage::ReadingPage(QWidget *parent)
    : QScrollArea(parent)
{
    setObjectName(QStringLiteral("PageScroll"));
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    viewport()->setStyleSheet(QStringLiteral("background: transparent;"));

    auto *canvas = new QWidget;
    canvas->setObjectName(QStringLiteral("PageCanvas"));
    setWidget(canvas);

    auto *lay = new QVBoxLayout(canvas);
    lay->setContentsMargins(34, kContentTop, 34, 40);
    lay->setSpacing(16);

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
    const QStringList chipNames = { QStringLiteral("全部"), QStringLiteral("漫画"), QStringLiteral("小说") };
    for (int i = 0; i < chipNames.size(); ++i) {
        auto *chip = new QPushButton(chipNames[i], chips);
        chip->setObjectName(QStringLiteral("Chip"));
        chip->setCheckable(true);
        chip->setAutoExclusive(true);
        chip->setChecked(i == 0);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFocusPolicy(Qt::NoFocus);
        chipLay->addWidget(chip);
    }
    header->addWidget(chips, 0, Qt::AlignVCenter);
    lay->addLayout(header);

    // ---------- 继续阅读 ----------
    auto *secHead = new QHBoxLayout;
    secHead->addWidget(makeLabel(QStringLiteral("继续阅读"), QStringLiteral("SectionTitle"), canvas));
    secHead->addSpacing(8);
    secHead->addWidget(makeLabel(QStringLiteral("占位示意 · 第 10 步接入真实进度"), QStringLiteral("SectionHint"), canvas));
    secHead->addStretch(1);
    lay->addLayout(secHead);

    auto *continueRow = new QHBoxLayout;
    continueRow->setSpacing(16);
    struct ContinueItem { const char *title; const char *kind; const char *meta; int progress; bool novel; };
    const ContinueItem items[] = {
        { "山海拾遗",   "漫画", "第 12 话 · 已读 34%", 34, false },
        { "旧城手记",   "漫画", "第 3 卷  · 已读 62%", 62, false },
        { "长夜驿",     "小说", "第 18 章 · 已读 41%", 41, true  },
    };
    for (const ContinueItem &it : items) {
        auto *card = new QFrame(canvas);
        card->setObjectName(QStringLiteral("Card"));
        card->setFixedHeight(156);

        auto *cl = new QHBoxLayout(card);
        cl->setContentsMargins(16, 16, 18, 16);
        cl->setSpacing(16);

        auto *cover = new CoverPlaceholder(QString::fromUtf8(it.title), card);
        cover->setFixedSize(92, 124);
        cl->addWidget(cover, 0, Qt::AlignVCenter);

        auto *info = new QVBoxLayout;
        info->setContentsMargins(0, 2, 0, 2);
        info->setSpacing(8);

        auto *badge = makeLabel(QString::fromUtf8(it.kind), typeBadgeObject(it.novel), card);
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedHeight(20);
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        info->addWidget(badge, 0, Qt::AlignLeft);

        info->addWidget(makeLabel(QString::fromUtf8(it.title), QStringLiteral("CardTitle"), card));
        info->addWidget(makeLabel(QString::fromUtf8(it.meta), QStringLiteral("CardMeta"), card));
        info->addStretch(1);

        auto *bar = new QProgressBar(card);
        bar->setObjectName(QStringLiteral("Progress"));
        bar->setRange(0, 100);
        bar->setValue(it.progress);
        bar->setTextVisible(false);
        bar->setFixedHeight(5);
        info->addWidget(bar);

        cl->addLayout(info, 1);
        continueRow->addWidget(card, 1);
    }
    lay->addLayout(continueRow);

    // ---------- 待读清单 + 阅读历史（并排两张卡片） ----------
    auto *twoCol = new QHBoxLayout;
    twoCol->setSpacing(16);

    // 左：待读清单
    auto *wantCard = new QFrame(canvas);
    wantCard->setObjectName(QStringLiteral("Card"));
    auto *wantLay = new QVBoxLayout(wantCard);
    wantLay->setContentsMargins(20, 18, 20, 18);
    wantLay->setSpacing(12);
    {
        auto *head = new QHBoxLayout;
        head->addWidget(makeLabel(QStringLiteral("待读清单"), QStringLiteral("SectionTitle"), wantCard));
        head->addSpacing(8);
        head->addWidget(makeLabel(QStringLiteral("Alt + W 添加 · 可拖拽排序（后续）"),
                                  QStringLiteral("SectionHint"), wantCard));
        head->addStretch(1);
        wantLay->addLayout(head);

        struct WantItem { const char *title; const char *meta; bool novel; };
        const WantItem wants[] = {
            { "北岸来信",   "小说 · 待读 · 12.6 万字", true  },
            { "纸上博物馆", "漫画 · 待读 · 共 3 卷",   false },
            { "冬日手帖",   "小说 · 待读 · 已读 0%",   true  },
        };
        for (const WantItem &w : wants) {
            auto *row = new QHBoxLayout;
            row->setSpacing(12);
            auto *cover = new CoverPlaceholder(QString::fromUtf8(w.title), wantCard);
            cover->setFixedSize(40, 54);
            row->addWidget(cover);

            auto *col = new QVBoxLayout;
            col->setSpacing(5);
            col->addStretch(1);
            col->addWidget(makeLabel(QString::fromUtf8(w.title), QStringLiteral("RowTitle"), wantCard));
            col->addWidget(makeLabel(QString::fromUtf8(w.meta), QStringLiteral("RowMeta"), wantCard));
            col->addStretch(1);
            row->addLayout(col, 1);

            auto *tag = makeLabel(w.novel ? QStringLiteral("小说") : QStringLiteral("漫画"),
                                  typeBadgeObject(w.novel), wantCard);
            tag->setAlignment(Qt::AlignCenter);
            tag->setFixedHeight(20);
            tag->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            row->addWidget(tag, 0, Qt::AlignVCenter);
            wantLay->addLayout(row);
        }
        wantLay->addStretch(1);
    }
    twoCol->addWidget(wantCard, 1);

    // 右：阅读历史（时间轴占位）
    auto *histCard = new QFrame(canvas);
    histCard->setObjectName(QStringLiteral("Card"));
    auto *histLay = new QVBoxLayout(histCard);
    histLay->setContentsMargins(20, 18, 20, 18);
    histLay->setSpacing(12);
    {
        auto *head = new QHBoxLayout;
        head->addWidget(makeLabel(QStringLiteral("阅读历史"), QStringLiteral("SectionTitle"), histCard));
        head->addSpacing(8);
        head->addWidget(makeLabel(QStringLiteral("时间轴 · 第 10 步接入"), QStringLiteral("SectionHint"), histCard));
        head->addStretch(1);
        histLay->addLayout(head);

        struct HistItem { const char *when; const char *what; bool novel; };
        const HistItem hists[] = {
            { "今天 21:14",  "长夜驿 · 第 18 章",     true  },
            { "昨天 23:02",  "山海拾遗 · 第 12 话",   false },
            { "周一 20:37",  "旧城手记 · 第 3 卷",    false },
            { "上周日 19:50", "北岸来信 · 第 2 章",    true  },
        };
        for (const HistItem &h : hists) {
            auto *row = new QHBoxLayout;
            row->setSpacing(12);
            auto *dot = new QFrame(histCard);
            dot->setObjectName(QStringLiteral("TimelineDot"));
            dot->setFixedSize(7, 7);
            row->addWidget(dot, 0, Qt::AlignTop | Qt::AlignHCenter);
            row->addWidget(makeLabel(QString::fromUtf8(h.when), QStringLiteral("RowMeta"), histCard), 0, Qt::AlignTop);
            row->addWidget(makeLabel(QString::fromUtf8(h.what), QStringLiteral("RowTitle"), histCard), 1, Qt::AlignTop);
            auto *tag = makeLabel(h.novel ? QStringLiteral("小说") : QStringLiteral("漫画"),
                                  typeBadgeObject(h.novel), histCard);
            tag->setAlignment(Qt::AlignCenter);
            tag->setFixedHeight(20);
            tag->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            row->addWidget(tag, 0, Qt::AlignTop);
            histLay->addLayout(row);
        }
        histLay->addWidget(makeLine(histCard, 190));
        histLay->addStretch(1);
    }
    twoCol->addWidget(histCard, 1);
    lay->addLayout(twoCol);

    // ---------- 阅读统计（占位柱状图） ----------
    auto *statCard = new QFrame(canvas);
    statCard->setObjectName(QStringLiteral("Card"));
    auto *statLay = new QVBoxLayout(statCard);
    statLay->setContentsMargins(20, 18, 20, 18);
    statLay->setSpacing(12);
    {
        auto *head = new QHBoxLayout;
        head->addWidget(makeLabel(QStringLiteral("阅读统计"), QStringLiteral("SectionTitle"), statCard));
        head->addSpacing(8);
        head->addWidget(makeLabel(QStringLiteral("热力图 / 时长分布 / 月度报告 · 漫画与小说分开统计（占位）"),
                                  QStringLiteral("SectionHint"), statCard));
        head->addStretch(1);
        statLay->addLayout(head);

        auto *bars = new QHBoxLayout;
        bars->setSpacing(8);
        const int heights[] = { 18, 30, 24, 46, 38, 58, 42, 66, 52, 34, 48, 28, 20, 40 };
        for (int i = 0; i < int(sizeof(heights) / sizeof(heights[0])); ++i) {
            auto *bar = new QFrame(statCard);
            bar->setObjectName(i == 7 ? QStringLiteral("StatBarAccent") : QStringLiteral("StatBar"));
            bar->setFixedSize(14, heights[i]);
            bars->addWidget(bar, 0, Qt::AlignBottom);
        }
        bars->addStretch(1);
        auto *barsHost = new QWidget(statCard);
        barsHost->setFixedHeight(74);
        barsHost->setLayout(bars);
        statLay->addWidget(barsHost);
    }
    lay->addWidget(statCard);

    lay->addStretch(1);
}
