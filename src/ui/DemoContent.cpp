#include "DemoContent.h"

#include "TitleBar.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace {

// 一条“文字行”占位
QFrame *makeLine(QWidget *parent, int width)
{
    auto *line = new QFrame(parent);
    line->setObjectName(QStringLiteral("DemoLine"));
    line->setFixedSize(width, 8);
    return line;
}

} // namespace

DemoContent::DemoContent(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("ContentCanvas"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto *lay = new QVBoxLayout(this);
    // 顶部留出标题栏高度 + 一点空隙：初始状态下第一张卡片刚好在标题栏下面
    lay->setContentsMargins(36, TitleBar::kHeight + 20, 36, 40);
    lay->setSpacing(14);

    auto *tip = new QLabel(
        QStringLiteral("滚动占位区（仅用于演示毛玻璃吸顶，后续替换为真实页面）—— 往下滚，内容会从标题栏下面穿过"), this);
    tip->setObjectName(QStringLiteral("DemoTip"));
    lay->addWidget(tip);
    lay->addSpacing(4);

    // 封面占位色块：几种偏暖的纸感淡色，滚到标题栏下面时模糊效果最明显
    const char *coverTints[] = { "#d9b48f", "#cf9d8a", "#c9b79c" };
    const int lineWidths[] = { 320, 260, 360, 210 };
    const int pageCounts[] = { 12, 8, 24, 16, 6 };   // 随便编的“页数”，纯视觉占位

    for (int i = 0; i < 26; ++i) {
        auto *card = new QFrame(this);
        card->setObjectName(QStringLiteral("DemoCard"));
        card->setFixedHeight(92);

        auto *hl = new QHBoxLayout(card);
        hl->setContentsMargins(14, 12, 14, 12);
        hl->setSpacing(16);

        // 封面占位块
        auto *cover = new QFrame(card);
        cover->setFixedSize(52, 68);
        cover->setStyleSheet(QStringLiteral("background: %1; border-radius: 4px;")
                             .arg(QString::fromLatin1(coverTints[i % 3])));
        hl->addWidget(cover);

        auto *vl = new QVBoxLayout;
        vl->setContentsMargins(0, 2, 0, 0);
        vl->setSpacing(9);

        auto *title = new QLabel(QStringLiteral("示例条目 %1").arg(i + 1, 2, 10, QChar('0')), card);
        title->setObjectName(QStringLiteral("DemoTitle"));
        vl->addWidget(title, 0, Qt::AlignLeft);

        auto *meta = new QLabel(
            QStringLiteral("占位元信息 · 第 %1 卷 · %2 页").arg(i + 1).arg(pageCounts[i % 5]), card);
        meta->setObjectName(QStringLiteral("DemoMeta"));
        vl->addWidget(meta, 0, Qt::AlignLeft);

        auto *lines = new QHBoxLayout;
        lines->setSpacing(10);
        lines->addWidget(makeLine(card, lineWidths[i % 4]));
        lines->addWidget(makeLine(card, lineWidths[(i + 1) % 4] / 2));
        lines->addStretch(1);
        vl->addLayout(lines);
        vl->addStretch(1);

        hl->addLayout(vl, 1);
        lay->addWidget(card);
    }

    lay->addStretch(1);
}
