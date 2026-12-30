#include "ShelfPage.h"

#include "../CoverPlaceholder.h"
#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace {

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;
constexpr int kMaxContentWidth = 1000;
constexpr int kColumns = 5;
constexpr int kCoverHeight = 232;

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(objectName);
    return l;
}

struct BookItem {
    const char *title;
    const char *kind;
    const char *meta;
    bool novel;
};

} // namespace

ShelfPage::ShelfPage(QWidget *parent)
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

    // 外层：左右两侧弹簧 + 限宽的内层容器，把书架居中
    // （内层的 stretch 给 1000：窗口够宽时它先长到最大 1000，多出来的宽度再平分给两侧弹簧；
    //   窗口变窄时它自动缩回可用宽度）
    auto *outer = new QHBoxLayout(canvas);
    outer->setContentsMargins(34, kContentTop, 34, 40);
    outer->setSpacing(0);
    outer->addStretch(1);

    auto *inner = new QWidget(canvas);
    inner->setObjectName(QStringLiteral("PageCanvas"));
    inner->setMaximumWidth(kMaxContentWidth);
    inner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    outer->addWidget(inner, 1000);
    outer->addStretch(1);

    auto *lay = new QVBoxLayout(inner);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(16);

    // ---------- 页头 ----------
    auto *header = new QHBoxLayout;
    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(QStringLiteral("书架"), QStringLiteral("PageTitle"), inner));
    titleCol->addWidget(makeLabel(QStringLiteral("本地漫画与小说 · 第 5 步骨架，下面是占位卡片"),
                                  QStringLiteral("PageSub"), inner));
    header->addLayout(titleCol);
    header->addStretch(1);
    header->addWidget(makeLabel(QStringLiteral("全部 15  ·  漫画 9  ·  小说 6（占位）"),
                                QStringLiteral("SectionHint"), inner), 0, Qt::AlignBottom);
    lay->addLayout(header);

    // ---------- 15 张占位书卡 ----------
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(22);
    for (int c = 0; c < kColumns; ++c)
        grid->setColumnStretch(c, 1);

    const BookItem books[] = {
        { "山海拾遗",   "漫画", "第 12 话 · 48 页",       false },
        { "旧城手记",   "漫画", "第 3 卷 · 36 页",        false },
        { "长夜驿",     "小说", "12.4 万字 · 已读 41%",   true  },
        { "雾港来信",   "小说", "8.6 万字 · 已读 12%",    true  },
        { "纸上博物馆", "漫画", "第 2 话 · 52 页",        false },
        { "春日手帖",   "小说", "6.2 万字 · 未读",        true  },
        { "铁轨尽头",   "漫画", "第 5 话 · 40 页",        false },
        { "潮汐图鉴",   "漫画", "第 1 卷 · 60 页",        false },
        { "灯下漫笔",   "小说", "9.8 万字 · 已读 30%",    true  },
        { "风从北边来", "小说", "7.1 万字 · 未读",        true  },
        { "墨色黎明",   "漫画", "第 8 话 · 44 页",        false },
        { "旧书铺",     "漫画", "第 2 卷 · 38 页",        false },
        { "雪落无声",   "小说", "11.2 万字 · 已读 55%",   true  },
        { "南窗小记",   "小说", "5.4 万字 · 未读",        true  },
        { "纸飞机",     "漫画", "第 4 话 · 32 页",        false },
    };
    const int count = int(sizeof(books) / sizeof(books[0]));
    for (int i = 0; i < count; ++i) {
        const BookItem &b = books[i];
        auto *card = new QWidget(inner);
        card->setObjectName(QStringLiteral("ShelfCard"));

        auto *cl = new QVBoxLayout(card);
        cl->setContentsMargins(0, 0, 0, 0);
        cl->setSpacing(8);

        auto *cover = new CoverPlaceholder(QString::fromUtf8(b.title), card);
        cover->setFixedHeight(kCoverHeight);
        cl->addWidget(cover);

        // 标题 + 类型角标
        auto *titleRow = new QHBoxLayout;
        titleRow->setSpacing(6);
        auto *title = makeLabel(QString::fromUtf8(b.title), QStringLiteral("ShelfTitle"), card);
        title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        titleRow->addWidget(title, 1);

        auto *badge = makeLabel(QString::fromUtf8(b.kind),
                                b.novel ? QStringLiteral("TypeBadge") : QStringLiteral("TypeBadgeMuted"),
                                card);
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedHeight(20);
        badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        titleRow->addWidget(badge, 0, Qt::AlignVCenter);
        cl->addLayout(titleRow);

        auto *meta = makeLabel(QString::fromUtf8(b.meta), QStringLiteral("CardMeta"), card);
        meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        cl->addWidget(meta);

        grid->addWidget(card, i / kColumns, i % kColumns);
    }
    lay->addLayout(grid);
    lay->addStretch(1);
}
