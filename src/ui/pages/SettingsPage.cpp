#include "SettingsPage.h"

#include "../Theme.h"
#include "../TitleBar.h"
#include "../TopBar.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

namespace {

constexpr int kContentTop = TitleBar::kHeight + TopBar::kHeight + 20;

QLabel *makeLabel(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(objectName);
    return l;
}

struct Category {
    const char *name;
    const char *desc;
    QStringList rows;
};

const QList<Category> &categories()
{
    static const QList<Category> list = {
        { "通用", "启动、窗口与语言相关的基础选项。",
          { QStringLiteral("启动时打开"), QStringLiteral("窗口位置与大小记忆"), QStringLiteral("界面语言") } },
        { "外观与主题", "纸白底色 + 赭石棕强调色的主题体系。",
          { QStringLiteral("主题模式"), QStringLiteral("强调色（赭石棕）"), QStringLiteral("界面字体与字号") } },
        { "阅读", "漫画与小说共用的阅读偏好，小说排版也在这里。",
          { QStringLiteral("默认阅读模式（单页 / 双页 / 卷轴）"), QStringLiteral("小说字号与行距"),
            QStringLiteral("预加载页数与缓存上限") } },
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

SettingsPage::SettingsPage(QWidget *parent)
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

    // ---------- 页头 ----------
    auto *titleCol = new QVBoxLayout;
    titleCol->setSpacing(4);
    titleCol->addWidget(makeLabel(QStringLiteral("设置"), QStringLiteral("PageTitle"), canvas));
    titleCol->addWidget(makeLabel(QStringLiteral("先搭好分类与详情的结构，具体选项在第 12 步逐项接入"),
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

    const QList<Category> &cats = categories();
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

void SettingsPage::showCategory(int index)
{
    const QList<Category> &cats = categories();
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

    // 重新生成占位设置行：左边选项名，右边“待接入”小标签
    for (int i = 0; i < cats[index].rows.size(); ++i) {
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("SettingRow"));
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 13, 0, 13);
        rl->setSpacing(12);

        auto *name = makeLabel(cats[index].rows[i], QStringLiteral("RowTitle"), row);
        rl->addWidget(name, 1);

        auto *pill = makeLabel(QStringLiteral("待接入"), QStringLiteral("Pill"), row);
        pill->setAlignment(Qt::AlignCenter);
        pill->setFixedHeight(22);
        pill->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        rl->addWidget(pill, 0, Qt::AlignVCenter);

        m_rowsLayout->addWidget(row);

        if (i + 1 < cats[index].rows.size()) {
            auto *line = new QFrame;
            line->setObjectName(QStringLiteral("SettingLine"));
            line->setFixedHeight(1);
            m_rowsLayout->addWidget(line);
        }
    }
}
