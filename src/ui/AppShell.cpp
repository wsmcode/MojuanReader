#include "AppShell.h"

#include "SideBar.h"
#include "Theme.h"
#include "TitleBar.h"
#include "TopBar.h"
#include "pages/ReadingPage.h"
#include "pages/SettingsPage.h"
#include "pages/ShelfPage.h"

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QWheelEvent>

AppShell::AppShell(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("AppShell"));
    applyStyle();

    // 子控件顺序：导航栏 -> 页面栈 -> 工具栏（越后越靠上）
    m_sideBar = new SideBar(this);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("PageStack"));
    m_reading = new ReadingPage(m_stack);
    m_shelf = new ShelfPage(m_stack);
    m_settings = new SettingsPage(m_stack);
    m_stack->addWidget(m_reading);
    m_stack->addWidget(m_shelf);
    m_stack->addWidget(m_settings);

    m_topBar = new TopBar(this);

    connect(m_sideBar, &SideBar::pageRequested, this, &AppShell::showPage);
    connect(m_sideBar, &SideBar::menuRequested, this, &AppShell::showOverflowMenu);
    connect(m_topBar, &TopBar::toolTriggered, this, [this](const QString &id) {
        // 第 5 步骨架：工具按钮只做占位反馈，具体功能在后续步骤接到各自页面
        Q_UNUSED(id)
    });

    // 三个页面滚动时都通知外壳刷新毛玻璃
    for (QScrollArea *page : { static_cast<QScrollArea *>(m_reading),
                               static_cast<QScrollArea *>(m_shelf),
                               static_cast<QScrollArea *>(m_settings) }) {
        connect(page->verticalScrollBar(), &QScrollBar::valueChanged, this, &AppShell::contentScrolled);
    }

    // 右上角对齐：
    // 页面栈铺满整个右侧（从卡片最顶部开始，内容从毛玻璃下面穿过）
    // 工具栏浮在页面栈上方，顶部贴着标题栏下沿
    showPage(0);
}

void AppShell::applyStyle()
{
    // 样式集中写在这里：纸白 + 墨色 + 赭石棕，圆角统一 8px / 6px
    // 颜色写死为 Theme.h 里的同一组数值（QSS 里不能直接引用 C++ 常量，改色时两边一起改）
    setStyleSheet(QStringLiteral(R"QSS(
/* ---------- 页面滚动区 ---------- */
QScrollArea#PageScroll { border: none; background: transparent; }
#PageCanvas { background: transparent; }
#PageStack { background: transparent; border: none; }

/* ---------- 页面文字 ---------- */
QLabel#PageTitle    { color: #1c1a15; font-size: 24px; font-weight: 600; background: transparent; }
QLabel#PageSub      { color: #8c8578; font-size: 12px; background: transparent; }
QLabel#SectionTitle { color: #1c1a15; font-size: 14px; font-weight: 600; background: transparent; }
QLabel#SectionHint  { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#CardTitle    { color: #1c1a15; font-size: 15px; font-weight: 600; background: transparent; }
QLabel#CardMeta     { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#RowTitle     { color: #1c1a15; font-size: 12px; font-weight: 500; background: transparent; }
QLabel#RowMeta      { color: #8c8578; font-size: 11px; background: transparent; }
QLabel#ShelfTitle   { color: #1c1a15; font-size: 13px; font-weight: 600; background: transparent; }
QLabel#DetailTitle  { color: #1c1a15; font-size: 16px; font-weight: 600; background: transparent; }

/* ---------- 卡片 ---------- */
QFrame#Card {
    background: #fbfaf6;
    border: 1px solid #e1dcd0;
    border-radius: 8px;
}

/* ---------- 类型角标：小说用淡赭石强调，漫画用中性纸色 ---------- */
QLabel#TypeBadge {
    color: #865127;
    background: #f0e4d5;
    border: 1px solid #e7d3bc;
    border-radius: 9px;
    padding: 0 7px;
    font-size: 10px;
    font-weight: 600;
}
QLabel#TypeBadgeMuted {
    color: #8c8578;
    background: #f1eee6;
    border: 1px solid #e6e2d7;
    border-radius: 9px;
    padding: 0 7px;
    font-size: 10px;
}
QLabel#Pill {
    color: #8c8578;
    background: #f1eee6;
    border: 1px solid #e6e2d7;
    border-radius: 11px;
    padding: 0 10px;
    font-size: 10px;
}

/* ---------- 筛选胶囊（全部 / 漫画 / 小说） ---------- */
QPushButton#Chip {
    border: 1px solid transparent;
    background: transparent;
    color: #8c8578;
    border-radius: 14px;
    padding: 5px 14px;
    font-size: 12px;
}
QPushButton#Chip:hover { background: rgba(28, 26, 21, 0.05); color: #4a453b; }
QPushButton#Chip:checked {
    background: #f0e4d5;
    border-color: #e7d3bc;
    color: #865127;
    font-weight: 600;
}

/* ---------- 占位元素 ---------- */
QFrame#PlaceholderLine { background: #ece8dd; border: none; border-radius: 4px; }
QFrame#TimelineDot { background: #9a5f2f; border: none; border-radius: 3px; }
QFrame#StatBar { background: #e5dfd2; border: none; border-radius: 3px; }
QFrame#StatBarAccent { background: #9a5f2f; border: none; border-radius: 3px; }

/* ---------- 小巧的进度条 ---------- */
QProgressBar#Progress {
    background: #ece8dd;
    border: none;
    border-radius: 3px;
    max-height: 5px;
}
QProgressBar#Progress::chunk {
    background: #9a5f2f;
    border-radius: 3px;
}

/* ---------- 顶部工具栏按钮 ---------- */
QToolButton#ToolBtn {
    border: none;
    background: transparent;
    color: #4a453b;
    font-size: 12px;
    padding: 0 9px;
    border-radius: 7px;
}
QToolButton#ToolBtn:hover { background: rgba(28, 26, 21, 0.06); color: #1c1a15; }
QToolButton#ToolBtn:pressed { background: rgba(28, 26, 21, 0.10); }

QToolButton#PrimaryToolBtn {
    border: none;
    background: #9a5f2f;
    color: #fbfaf6;
    font-size: 12px;
    font-weight: 600;
    padding: 0 11px;
    border-radius: 7px;
}
QToolButton#PrimaryToolBtn:hover { background: #865127; }
QToolButton#PrimaryToolBtn:pressed { background: #74441f; }

QToolButton#SearchBtn {
    border: none;
    background: transparent;
    border-radius: 14px;
    padding: 0;
}
QToolButton#SearchBtn:hover { background: rgba(28, 26, 21, 0.06); }
QToolButton#SearchBtn:pressed { background: rgba(28, 26, 21, 0.10); }

QLineEdit#SearchEdit {
    background: rgba(251, 250, 246, 0.92);
    border: 1px solid #e1dcd0;
    border-radius: 14px;
    padding: 0 11px;
    color: #1c1a15;
    font-size: 12px;
    selection-background-color: #e6d6c2;
    selection-color: #1c1a15;
}
QLineEdit#SearchEdit:focus { border: 1px solid #c2a382; }

/* ---------- 设置页 ---------- */
QPushButton#SettingsNav {
    border: none;
    background: transparent;
    color: #4a453b;
    font-size: 12px;
    text-align: left;
    padding: 0 12px;
    border-radius: 6px;
}
QPushButton#SettingsNav:hover { background: rgba(28, 26, 21, 0.05); color: #1c1a15; }
QPushButton#SettingsNav:checked {
    background: #f0e4d5;
    color: #865127;
    font-weight: 600;
}
QFrame#SettingLine { background: #eeeae0; border: none; }

/* ---------- 溢出菜单 ---------- */
QMenu {
    background: #fbfaf6;
    border: 1px solid #e1dcd0;
    border-radius: 8px;
    padding: 6px;
    color: #1c1a15;
    font-size: 12px;
}
QMenu::item { padding: 7px 24px 7px 12px; border-radius: 4px; }
QMenu::item:selected { background: #efe6d9; }
QMenu::item:disabled { color: #b3ab9c; }
QMenu::separator { height: 1px; background: #e9e5da; margin: 5px 8px; }
)QSS"));
}

QWidget *AppShell::pageStack() const
{
    return m_stack;
}

void AppShell::showPage(int index)
{
    if (index < 0 || index >= m_stack->count())
        return;
    m_currentPage = index;
    m_stack->setCurrentIndex(index);
    m_sideBar->setCurrentIndex(index);
    m_topBar->setPage(index);
    emit contentScrolled();   // 切页后毛玻璃快照要重抓
}

void AppShell::scrollActiveByWheel(QWheelEvent *event)
{
    if (auto *page = qobject_cast<QScrollArea *>(m_stack->currentWidget())) {
        QCoreApplication::sendEvent(page->viewport(), event);
        event->accept();
    }
}

void AppShell::showOverflowMenu(const QPoint &globalPos)
{
    // 溢出菜单：第 5 步只占位，条目与快捷键按需求文档先列出来，具体动作后续接
    QMenu menu(this);
    // QMenu 是独立的弹出顶层窗口，父控件的样式表不会作用到它，这里单独给它套纸白主题
    menu.setStyleSheet(QStringLiteral(R"QSS(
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
    )QSS"));
    menu.setMinimumWidth(236);
    struct Item { const char *text; const char *shortcut; bool enabled; };
    const Item items[] = {
        { "导入漫画 / 小说…",  "Ctrl+O",       false },
        { "添加当前到待读",    "Alt+W",        false },
        { "收藏…",             "Ctrl+D",       false },
        { "隐私模式",          "Ctrl+Shift+P", false },
    };
    for (const Item &it : items) {
        QAction *act = menu.addAction(QStringLiteral("%1    %2")
                                      .arg(QString::fromUtf8(it.text), QString::fromLatin1(it.shortcut)));
        act->setEnabled(it.enabled);
    }
    menu.addSeparator();
    QAction *about = menu.addAction(QStringLiteral("关于墨卷（占位）"));
    about->setEnabled(false);
    menu.exec(globalPos);
}

void AppShell::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);

    const int rightWidth = qMax(0, width() - SideBar::kWidth);
    m_sideBar->setGeometry(0, 0, SideBar::kWidth, height());
    m_stack->setGeometry(SideBar::kWidth, 0, rightWidth, height());
    m_topBar->setGeometry(SideBar::kWidth, TitleBar::kHeight, rightWidth, TopBar::kHeight);
    m_topBar->raise();

    emit contentScrolled();   // 尺寸变了，标题栏 / 工具栏的毛玻璃快照要重抓
}

void AppShell::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    // 外壳本身不画底色：纸白由 FramelessWindow 的圆角卡片统一绘制
}
