#pragma once

#include <QHash>
#include <QList>
#include <QPoint>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

class AppSettings;
class BookDetailPage;
class Database;
class ImportQueue;
class QLabel;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QWheelEvent;
class ReadingWindow;
class ReadingPage;
class SettingsPage;
class ShelfPage;
class SideBar;
class TopBar;

/**
 * 主界面外壳（第 5 步骨架 + 第 8 步接真实数据 / 导入入口）：
 *
 *  ┌────────┬──────────────────────────────┐
 *  │ 标题栏（毛玻璃，由 FramelessWindow 管）      │ 38px
 *  ├────────┼──────────────────────────────┤
 *  │ 三道杠  │ 顶部工具栏（毛玻璃，TopBar）      │ 46px
 *  │ 阅读   │──────────────────────────────│
 *  │ 书架   │ 页面滚动区（QStackedWidget）      │
 *  │ ...    │   阅读 / 书架 / 设置             │
 *  │ 设置   │                              │
 *  └────────┴──────────────────────────────┘
 *
 *  - 左侧 SideBar 固定 76px 宽
 *  - 右侧页面栈从卡片最顶部开始铺到最底部（高度包含标题栏那 38px），
 *    每页内容顶部自己留出 标题栏 + 工具栏 的空白：滚动时内容会从工具栏和标题栏下面穿过，
 *    由 FramelessWindow 抓取快照做成毛玻璃
 *  - TopBar 浮在页面栈上方（y = 标题栏高度），不放进页面滚动区里
 *  - 第 8 步起：TopBar 的 导入 / 网格 / 列表 / 排序 / 筛选 接到 ShelfPage 与 ImportQueue；
 *    底部右下角有一块纸白 Toast 显示导入进度和结果
 */
class AppShell : public QWidget
{
    Q_OBJECT
public:
    explicit AppShell(Database *database, AppSettings *settings, const QString &libraryRoot,
                      QWidget *parent = nullptr);
    ~AppShell() override;

    SideBar *sideBar() const { return m_sideBar; }
    TopBar *topBar() const { return m_topBar; }
    QWidget *pageStack() const;          // 供 FramelessWindow 抓工具栏下方的毛玻璃快照

    // 页面切换：0 阅读 / 1 书架 / 2 设置（简介页为堆栈里的第 4 页，只通过 showBookDetail 进入）
    void showPage(int index);
    int currentPageIndex() const { return m_currentPage; }

    // 鼠标停在毛玻璃标题栏上滚轮时，把滚动交给当前页面
    void scrollActiveByWheel(QWheelEvent *event);

    // 独立阅读窗口（第 11 步）：同书已开则提到前面；超过 maxWindows 先关掉最早打开的
    void openReader(qint64 bookId);
    void openReaderAt(qint64 bookId, qint64 startFileId);   // 从指定分集开始阅读（双击分集）
    void closeAllReaders();

    // 外观变化后重刷全局样式与自绘控件；隐私模式变化后重载阅读页历史区
    void refreshAppearance();
    void reloadForPrivacy();

signals:
    // 当前页面滚动 / 切页 / 尺寸变化时发出：FramelessWindow 收到后刷新标题栏和工具栏的毛玻璃
    void contentScrolled();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    // 拖拽导入：把文件夹 / 压缩包 / TXT 直接拖进窗口
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void applyStyle();
    void showOverflowMenu(const QPoint &globalPos);
    void showBookDetail(qint64 bookId);
    void onToolTriggered(const QString &id, const QPoint &globalPos);
    void showImportMenu(const QPoint &globalPos);
    void promptFolderImport(const QString &folderPath);
    void startImport(const QStringList &paths, qint64 targetCollectionId = 0);
    void startEpisodeImport(const QString &title, const QStringList &paths);
    void startFolderGroupsImport(const QStringList &paths, const QHash<QString, QString> &groups);
    void launchImport(const QStringList &paths, qint64 targetCollectionId,
                      const QHash<QString, QString> &subfolderGroups, const QString &episodeTitle);
    qint64 ensureCollectionId(const QString &name, QString *error = nullptr);
    void showSortMenu(const QPoint &globalPos);
    void showFilterMenu(const QPoint &globalPos);
    void showWantReadMenu(const QPoint &globalPos);
    void syncShelfToolState();
    void showToast(const QString &text, int durationMs = 4200);
    void positionToast();
    void positionReaderWindow(ReadingWindow *reader);
    void onReaderClosed(qint64 bookId);

    // 第 21 步：统一快捷键动作（同一份动作同时供快捷键、溢出菜单与快捷键一览使用）
    void installShortcuts();
    void triggerImportShortcut();
    void triggerAddWantRead();
    void togglePrivacyShortcut();
    void triggerFavoriteShortcut();
    void triggerShelfViewShortcut(bool grid);

    Database *m_database = nullptr;
    AppSettings *m_settings = nullptr;
    QString m_libraryRoot;
    QString m_lastImportDir;

    SideBar *m_sideBar = nullptr;
    TopBar *m_topBar = nullptr;
    QStackedWidget *m_stack = nullptr;
    ReadingPage *m_reading = nullptr;
    ShelfPage *m_shelf = nullptr;
    SettingsPage *m_settingsPage = nullptr;
    BookDetailPage *m_detail = nullptr;
    int m_currentPage = 0;
    bool m_shelfDirty = false;   // 简介页 / 阅读窗口改过书库数据才在切回书架时重查，避免每次切页重建卡片闪烁

    ImportQueue *m_importQueue = nullptr;
    bool m_importRunning = false;

    QList<QPointer<ReadingWindow>> m_readers;

    QLabel *m_toast = nullptr;
    QTimer *m_toastTimer = nullptr;
    QString m_toastPlain;   // Toast 的纯文本（用于按字体宽度精确计算气泡大小）
};
