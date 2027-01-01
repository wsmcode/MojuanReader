#include "HelpDialogs.h"

#include "Glyphs.h"
#include "L10n.h"
#include "PaperDialog.h"
#include "Theme.h"
#include "app/AppSettings.h"

#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QVBoxLayout>
#include <QVector>

#include <functional>

namespace {

class OnboardingArt : public QWidget
{
public:
    OnboardingArt(const QString &glyph, int index, QWidget *parent = nullptr)
        : QWidget(parent), m_glyph(glyph), m_index(index)
    {
        setFixedHeight(132);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setStep(const QString &glyph, int index)
    {
        m_glyph = glyph;
        m_index = index;
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF panel = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath clip;
        clip.addRoundedRect(panel, 12, 12);
        p.setClipPath(clip);
        p.fillRect(rect(), Theme::wash());

        // 极淡的装饰：右侧暖色圆与左下细线，不抢内容
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::mix(Theme::wash(), Theme::accent(), 0.10));
        p.drawEllipse(QPointF(width() - 72, height() + 18), 92, 92);
        p.setBrush(Theme::mix(Theme::wash(), Theme::accent(), 0.06));
        p.drawEllipse(QPointF(44, -8), 64, 64);

        const QPointF center(width() / 2.0, height() / 2.0);
        // 左侧小印章式步骤号
        p.setPen(Theme::withAlpha(Theme::accent(), 88));
        QFont numFont = font();
        numFont.setPixelSize(13);
        numFont.setBold(true);
        p.setFont(numFont);
        p.drawText(QRectF(24, height() / 2.0 - 12, 60, 24), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("%1 / 4").arg(m_index + 1, 2, 10, QLatin1Char('0')));

        // 中间图标圆角块
        const QRectF badge(center.x() - 35, center.y() - 35, 70, 70);
        p.setPen(QPen(Theme::withAlpha(Theme::accent(), 120), 1.2));
        p.setBrush(Theme::accentSoft());
        p.drawRoundedRect(badge, 20, 20);

        QFont iconFont;
        iconFont.setFamily(QStringLiteral("Segoe MDL2 Assets"));
        iconFont.setPixelSize(28);
        p.setFont(iconFont);
        p.setPen(Theme::accentDeep());
        p.drawText(badge, Qt::AlignCenter, m_glyph);

        // 图标两侧的三枚小点，呼应章节进度
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i) {
            const bool on = i <= m_index;
            p.setBrush(on ? Theme::withAlpha(Theme::accent(), 150) : Theme::withAlpha(Theme::hairline(), 170));
            const qreal x = width() - 80 - i * 14;
            p.drawEllipse(QPointF(x, height() / 2.0), on ? 3.4 : 2.4, on ? 3.4 : 2.4);
        }
    }

    QSize sizeHint() const override { return QSize(480, 132); }

private:
    QString m_glyph;
    int m_index = 0;
};

class StepDots : public QWidget
{
public:
    explicit StepDots(int count, QWidget *parent = nullptr)
        : QWidget(parent), m_count(count)
    {
        setFixedHeight(12);
        setMinimumWidth(count * 18 + 4);
    }

    void setIndex(int index) { m_index = index; update(); }
    QSize sizeHint() const override { return QSize(m_count * 18 + 4, 12); }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        int x = 0;
        for (int i = 0; i < m_count; ++i) {
            const bool active = (i == m_index);
            const qreal w = active ? 20.0 : 6.0;
            p.setBrush(active ? Theme::accent() : Theme::hairline());
            p.drawRoundedRect(QRectF(x, 3, w, 6), 3, 3);
            x += int(w) + 6;
        }
    }

private:
    int m_count = 4;
    int m_index = 0;
};

QPushButton *dialogButton(const QString &text, const QString &objectName, QWidget *parent)
{
    auto *btn = new QPushButton(text, parent);
    btn->setObjectName(objectName);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFocusPolicy(Qt::StrongFocus);
    btn->setFixedHeight(30);
    btn->setMinimumWidth(76);
    return btn;
}

struct OnboardingStep {
    QString title;
    QString body;
    QString glyph;
};

} // namespace

namespace HelpDialogs {

void showOnboarding(QWidget *parent, AppSettings *settings)
{
    const QVector<OnboardingStep> steps = {
        { L10n::ui(QStringLiteral("欢迎使用墨卷")),
          L10n::ui(QStringLiteral("墨卷是一个本地漫画与小说阅读器：把压缩包、文件夹和 TXT 小说收进书库，按漫画 / 小说分栏整理、阅读，并自动记录进度与阅读统计。\n\n所有书籍和数据都保存在本机，不联网也能使用。")),
          Glyphs::Shelf },
        { L10n::ui(QStringLiteral("导入与书架")),
          L10n::ui(QStringLiteral("按 Ctrl+O 或点顶部「导入」添加书籍；也支持直接拖入文件。\n\n书架支持网格 / 列表视图、排序与筛选、收藏夹和分类；按 Ctrl+F 搜索，按 Ctrl+1 / Ctrl+2 切换视图。")),
          Glyphs::Grid },
        { L10n::ui(QStringLiteral("简介、分集与阅读")),
          L10n::ui(QStringLiteral("点击封面打开简介：多集漫画会直接列出全部分集，单击选中、双击进入阅读。\n\n阅读窗口支持单页 / 双页 / 卷轴、底部选集、自动翻页和亮度对比度调整；按 Ctrl+M 可随时进入摸鱼伪装。")),
          Glyphs::Read },
        { L10n::ui(QStringLiteral("快捷键与个性化")),
          L10n::ui(QStringLiteral("Alt+W 加入待读 · Ctrl+D 收藏 · Ctrl+T 简繁转换 · Ctrl+Shift+P 隐私模式 · F5 刷新元数据。\n\n在「设置」里可以调整主题、界面语言、字号、高对比度模式，也可以随时重新打开这份引导或查看完整快捷键。")),
          Glyphs::Settings },
    };

    PaperDialog dlg(parent, L10n::ui(QStringLiteral("新手引导")));
    dlg.setModal(true);
    dlg.setFixedWidth(572);

    auto *art = new OnboardingArt(steps.first().glyph, 0, &dlg);
    dlg.bodyLayout()->addWidget(art);

    auto *title = new QLabel(steps.first().title, &dlg);
    title->setWordWrap(true);
    Theme::setStyle(title, QStringLiteral("color: #1c1a15; font-size: 19px; font-weight: 700;"));
    dlg.bodyLayout()->addWidget(title);

    auto *body = new QLabel(steps.first().body, &dlg);
    body->setWordWrap(true);
    body->setMinimumWidth(480);
    body->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    Theme::setStyle(body, QStringLiteral("color: #4a453b; font-size: 13px;"));
    dlg.bodyLayout()->addWidget(body);

    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(0, 6, 0, 0);
    foot->setSpacing(8);
    auto *dots = new StepDots(steps.size(), &dlg);
    foot->addWidget(dots, 0, Qt::AlignVCenter);
    foot->addStretch(1);

    auto *skipBtn = dialogButton(L10n::ui(QStringLiteral("跳过")), QStringLiteral("DialogSecondary"), &dlg);
    auto *prevBtn = dialogButton(L10n::ui(QStringLiteral("上一步")), QStringLiteral("DialogSecondary"), &dlg);
    auto *nextBtn = dialogButton(L10n::ui(QStringLiteral("下一步")), QStringLiteral("DialogPrimary"), &dlg);
    foot->addWidget(skipBtn);
    foot->addWidget(prevBtn);
    foot->addWidget(nextBtn);
    dlg.bodyLayout()->addSpacing(2);
    dlg.bodyLayout()->addLayout(foot);

    int index = 0;
    auto refresh = [&] {
        const OnboardingStep &s = steps.at(index);
        art->setStep(s.glyph, index);
        title->setText(s.title);
        body->setText(s.body);
        dots->setIndex(index);
        prevBtn->setVisible(index > 0);
        skipBtn->setVisible(index < steps.size() - 1);
        nextBtn->setText(index == steps.size() - 1 ? L10n::ui(QStringLiteral("开始使用"))
                                                   : L10n::ui(QStringLiteral("下一步")));
        nextBtn->setFocus(Qt::OtherFocusReason);
    };

    auto finish = [&] {
        if (settings)
            settings->setOnboardingDone(true);
        dlg.accept();
    };
    auto goNext = [&] {
        if (index >= steps.size() - 1) {
            finish();
            return;
        }
        ++index;
        refresh();
    };
    auto goPrev = [&] {
        if (index <= 0)
            return;
        --index;
        refresh();
    };

    QObject::connect(nextBtn, &QPushButton::clicked, &dlg, goNext);
    QObject::connect(prevBtn, &QPushButton::clicked, &dlg, goPrev);
    QObject::connect(skipBtn, &QPushButton::clicked, &dlg, [&] {
        if (settings)
            settings->setOnboardingDone(true);
        dlg.reject();
    });
    QObject::connect(&dlg, &QDialog::finished, &dlg, [settings](int) {
        if (settings)
            settings->setOnboardingDone(true);
    });

    auto *leftKey = new QShortcut(QKeySequence(Qt::Key_Left), &dlg);
    auto *rightKey = new QShortcut(QKeySequence(Qt::Key_Right), &dlg);
    QObject::connect(leftKey, &QShortcut::activated, &dlg, goPrev);
    QObject::connect(rightKey, &QShortcut::activated, &dlg, goNext);

    refresh();
    dlg.exec();
}

void showShortcutHelp(QWidget *parent)
{
    PaperDialog dlg(parent, L10n::ui(QStringLiteral("快捷键一览")));
    dlg.setModal(true);
    dlg.setFixedWidth(600);

    auto *intro = new QLabel(
            L10n::ui(QStringLiteral("所有快捷键都按当前所在页面生效；阅读窗口打开时，阅读器快捷键优先生效。")),
            &dlg);
    intro->setWordWrap(true);
    Theme::setStyle(intro, QStringLiteral("color: #4a453b; font-size: 12px;"));
    dlg.bodyLayout()->addWidget(intro);

    auto *scroll = new QScrollArea(&dlg);
    scroll->setObjectName(QStringLiteral("DialogScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMaximumHeight(480);

    auto *content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("DialogScrollContent"));
    Theme::setStyle(content, QStringLiteral("background: transparent;"));
    auto *lay = new QVBoxLayout(content);
    lay->setContentsMargins(14, 10, 14, 12);
    lay->setSpacing(2);

    auto addGroup = [&](const QString &name) {
        auto *group = new QLabel(name, content);
        Theme::setStyle(group, QStringLiteral("color: #8c8578; font-size: 11px; font-weight: 600;"));
        group->setContentsMargins(0, 8, 0, 4);
        lay->addWidget(group);
    };
    auto addRow = [&](const QString &key, const QString &desc) {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 2, 0, 2);
        row->setSpacing(12);
        auto *keyLab = new QLabel(key, content);
        keyLab->setAlignment(Qt::AlignCenter);
        keyLab->setFixedHeight(22);
        keyLab->setMinimumWidth(132);
        keyLab->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        Theme::setStyle(keyLab, QStringLiteral(
                "background: #f4eee3; color: #6f4724; border: 1px solid #e0d3c2;"
                "border-radius: 5px; padding: 2px 9px; font-size: 11px; font-weight: 600;"));
        auto *descLab = new QLabel(desc, content);
        descLab->setWordWrap(true);
        Theme::setStyle(descLab, QStringLiteral("color: #1c1a15; font-size: 12px;"));
        row->addWidget(keyLab, 0, Qt::AlignVCenter);
        row->addWidget(descLab, 1, Qt::AlignVCenter);
        lay->addLayout(row);
    };

    addGroup(L10n::ui(QStringLiteral("全局")));
    addRow(QStringLiteral("Ctrl+O"), L10n::ui(QStringLiteral("导入漫画 / 小说 / 文件夹")));
    addRow(QStringLiteral("Alt+W"), L10n::ui(QStringLiteral("把当前书籍（或书架第一本）加入待读清单")));
    addRow(QStringLiteral("Ctrl+Shift+P"), L10n::ui(QStringLiteral("开关隐私模式（隐藏封面与阅读历史）")));

    addGroup(L10n::ui(QStringLiteral("书架")));
    addRow(QStringLiteral("Ctrl+F"), L10n::ui(QStringLiteral("展开顶部搜索框并聚焦")));
    addRow(QStringLiteral("Ctrl+1 / Ctrl+2"), L10n::ui(QStringLiteral("切换网格视图 / 列表视图")));
    addRow(QStringLiteral("Ctrl+T"), L10n::ui(QStringLiteral("一键切换书名简繁（原地更新不闪屏）")));
    addRow(L10n::ui(QStringLiteral("方向键")), L10n::ui(QStringLiteral("在书架卡片之间移动焦点")));
    addRow(QStringLiteral("Enter / Space"), L10n::ui(QStringLiteral("打开当前焦点卡片的简介")));
    addRow(L10n::ui(QStringLiteral("Shift+F10 / 菜单键")), L10n::ui(QStringLiteral("打开当前卡片的右键菜单")));

    addGroup(L10n::ui(QStringLiteral("简介页")));
    addRow(QStringLiteral("Ctrl+D"), L10n::ui(QStringLiteral("收藏 / 取消收藏当前书籍")));
    addRow(QStringLiteral("F5"), L10n::ui(QStringLiteral("重新检测源文件并刷新元数据")));
    addRow(QStringLiteral("Esc"), L10n::ui(QStringLiteral("从简介页返回书架")));

    addGroup(L10n::ui(QStringLiteral("阅读窗口")));
    addRow(QStringLiteral("Ctrl+M / `"), L10n::ui(QStringLiteral("开关摸鱼模式（伪装成文档页）")));
    addRow(QStringLiteral("Ctrl+E"), L10n::ui(QStringLiteral("开关编辑模式（待「编辑漫画」阶段接入页面编辑）")));
    addRow(QStringLiteral("F11"), L10n::ui(QStringLiteral("全屏 / 退出全屏")));
    addRow(QStringLiteral("F1 / F2 / F3"), L10n::ui(QStringLiteral("单页 / 双页 / 卷轴模式")));
    addRow(L10n::ui(QStringLiteral("← → / PageUp PageDown")), L10n::ui(QStringLiteral("上一页 / 下一页")));
    addRow(QStringLiteral("G"), L10n::ui(QStringLiteral("打开跳页输入")));
    addRow(QStringLiteral("+ / - / 0"), L10n::ui(QStringLiteral("放大 / 缩小 / 恢复原始大小")));
    addRow(QStringLiteral("Esc"), L10n::ui(QStringLiteral("关闭浮层 / 退出全屏 / 关闭阅读窗口")));

    lay->addStretch(1);
    scroll->setWidget(content);
    dlg.bodyLayout()->addWidget(scroll);

    auto *okBtn = dlg.addFooter(QString(), L10n::ui(QStringLiteral("知道了")), PaperDialog::Primary);
    okBtn->setFocusPolicy(Qt::StrongFocus);
    okBtn->setFocus(Qt::OtherFocusReason);
    dlg.exec();
}

} // namespace HelpDialogs
