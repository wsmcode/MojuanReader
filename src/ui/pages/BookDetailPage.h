#pragma once

#include "data/Models.h"

#include <QHash>
#include <QList>
#include <QPixmap>
#include <QScrollArea>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <functional>
#include <optional>

class AppSettings;
class ComicSeries;
class CoverPlaceholder;
class Database;
class QFrame;
class QHBoxLayout;
class QImage;
class QLabel;
class QLayout;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTimer;
class QToolButton;
class QVBoxLayout;
class QWidget;

/**
 * “简介”页面（第 9 步，当前页模式）：
 *  - 默认是干净只读视图：封面 + 标题 / 作者 / 出版信息 + 星级 + 简介正文 + 文件信息 + 标签
 *  - 标题 / 作者 / 简介只有点击「编辑」后才出现输入框；「取消」放弃修改，「保存修改」写回书库并回到只读视图
 *  - 评分：1~5 颗星写回 books.favorite_level（0 表示未评分），再次点击同一颗可清除；
 *          星级右边有独立的「重置评分」按钮，误触后可一键清零回未评分
 *          （该字段历史上同时被书架“只看收藏 / 收藏优先”复用，等收藏夹 UI 接入后再拆分语义）
 *  - 标签：位于标题 / 收藏评分下方、操作按钮上方的标签区；默认只显示这本书已有的标签
 *          （不显示任何未关联标签，也不常驻输入框）；点右上角「添加」才展开“常用标签小池”面板
 *          （小池在 设置 → 标签 里从内置大池 + 自定义大池固定下来，存
 *          AppSettings::comicTagPool()/novelTagPool()）；面板底部还有一个「＋ 自定义标签…」入口，
 *          点开后才出现自定义输入框
 *  - 顶部工具栏的「返回书架」由 AppShell 负责切换，返回时保留书架的筛选 / 排序 / 搜索 / 滚动位置
 */
class BookDetailPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit BookDetailPage(Database *database, AppSettings *settings, QWidget *parent = nullptr);
    ~BookDetailPage() override;

    // 载入指定条目；找不到或数据库不可用时返回 false 并发出 messageRequested
    bool loadBook(qint64 bookId);
    qint64 bookId() const { return m_bookId; }

    // 第 21 步快捷键：Alt+W 加入待读（已在清单里只提示，不移出）；Ctrl+D 收藏 / 取消收藏当前书籍
    void addToReadingListShortcut();
    void toggleFavoriteShortcut();
    // 简介页 Esc：编辑态先退出编辑（返回 true），非编辑态交给外壳返回书架（返回 false）
    bool handleEscapeKey();

signals:
    void backRequested();
    void messageRequested(const QString &text);
    void bookChanged(qint64 bookId);   // 保存修改 / 评分 / 标签变化后发出
    void readRequested(qint64 bookId); // 点「开始阅读」：请求打开独立阅读窗口（第 11 步）
    void readEpisodeRequested(qint64 bookId, qint64 fileId); // 双击某一集：从该集第一页打开阅读窗口

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void refreshHeader();
    void refreshReadView();
    void refreshTags();
    void refreshStars();
    void scheduleStarRowHeal();
    void refreshReadingListButton();
    void refreshOrgSection();   // 简介页「阅读整理」：阅读状态 + 收藏夹
    void applyReadingState(ShelfQuery::ReadState state);
    void toggleBookFolder(qint64 folderId, bool inside);
    void createFolderAndAdd();
    void refreshFileInfo();
    bool sourceFileAvailable() const;
    void refreshMissingBanner();            // 文件丢失提示条：丢失原因、原存储位置与恢复按钮
    void recheckSourceFile();               // 「重新检测」：文件还在原位置（或换盘符后）时刷新记录
    void changeSourceLocation();            // 「更改存储位置…」：文件移动到新位置 / 改名后重新关联
    void ignoreMismatchedSource();          // 「忽略标记」：仅元数据不符可忽略；书名不符不可忽略
    void refreshMetadataFromStore();        // F5：从书库重新读取本页元数据（保留滚动位置）
    void enterEditMode();
    void leaveEditMode();
    void saveChanges();
    void changeCover();
    void toggleCoverPanel();
    void refreshCoverPanel();
    bool addCoverFromImage(const QImage &img, const QString &prefix, const QString &source,
                           int pageIndex, const QString &successMessage);
    void toggleCoverPagePicker();
    void buildCoverPagePicker();
    void stepCoverPick();
    void clearCoverPicker();
    void pickCoverFromPage(int page);
    void extractCoverFromPage(int page);
    void setActiveCover(qint64 coverId);
    void removeCover(qint64 coverId);
    void toggleEpisodePanel();
    void refreshEpisodePanel();
    void importEpisodeFile();
    void importEpisodeFolder();
    void detachEpisode(qint64 fileId);
    // 预览区：单本漫画全本缩略图（默认只加载前 5 页，其余页由用户点击后再按小批后台加载）
    void refreshPreview();
    void clearPreview();
    void startPreviewBatch(int from, bool autoContinue);
    void showAllPreviewPages();
    void autofillMetadataFromFilename();   // 按原始文件名补全标题 / 作者 / 出版年份（只补空字段）
    void useRawFilename();                 // 编辑态：把标题输入框换成完整原始文件名，供手动改回
    QString rawFilenameStem() const;       // 当前书文件记录的原始文件名（不带扩展名）
    void setFavoriteLevel(int level);
    void toggleReadingList();
    void toggleAddPanel();
    void openAddPanel();
    void closeAddPanel();
    void rebuildAddPanel();
    void setCustomTagRowVisible(bool visible);
    void togglePoolTag(const QString &name);
    bool addTagByName(const QString &name, const QString &kind);
    void addCustomTag();
    void removeTag(qint64 tagId);
    void revealInFolder();
    void showExportMenu();
    bool isTagAttached(const QString &name) const;
    QStringList smallTagPool() const;

    Database *m_database = nullptr;
    AppSettings *m_settings = nullptr;
    qint64 m_bookId = 0;
    std::optional<Book> m_book;
    QList<BookFile> m_files;
    QList<Tag> m_tags;
    int m_hoverStar = 0;   // 0 = 没有悬停，1~5 = 预览到第几颗星

    // 顶部封面 / 标题区
    CoverPlaceholder *m_cover = nullptr;
    QLabel *m_typeBadge = nullptr;
    QLabel *m_kindBadge = nullptr;
    QLabel *m_sourceBadge = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_metaLineLabel = nullptr;
    QLabel *m_favoriteState = nullptr;
    QPushButton *m_resetRatingBtn = nullptr;
    QPushButton *m_changeCoverBtn = nullptr;
    QPushButton *m_manageCoversBtn = nullptr;
    QList<BookCover> m_covers;
    QFrame *m_coverPanel = nullptr;
    QWidget *m_coverPanelHost = nullptr;
    QLayout *m_coverPanelLayout = nullptr;
    QWidget *m_coverExtractRow = nullptr;
    QPushButton *m_coverPickerBtn = nullptr;
    QWidget *m_coverPagePicker = nullptr;
    QWidget *m_coverPickHost = nullptr;
    QLayout *m_coverPickLayout = nullptr;
    QTimer *m_coverPickTimer = nullptr;
    bool m_coverPickerExpanded = false;
    int m_coverPickNext = 0;
    int m_coverPickTotal = 0;
    QList<QToolButton *> m_starButtons;
    QPushButton *m_readBtn = nullptr;
    QPushButton *m_wantBtn = nullptr;
    QPushButton *m_revealBtn = nullptr;
    QPushButton *m_exportBtn = nullptr;
    QPushButton *m_episodeBtn = nullptr;
    QFrame *m_episodePanel = nullptr;
    QWidget *m_episodeRowsHost = nullptr;
    QVBoxLayout *m_episodeRowsLayout = nullptr;
    QLabel *m_episodeSummary = nullptr;
    QList<QPushButton *> m_episodeKindBtns;   // 分集排列方式：有序 / 无序
    QList<QPushButton *> m_episodeViewBtns;   // 分集三种展示方式：紧凑 / 卡片 / 封面
    int m_episodeViewMode = 0;                // 0 = 紧凑胶囊（默认，图一），1 = 卡片网格（图二），2 = 封面横排（图三）
    bool m_episodeExpanded = false;           // 卡片 / 封面视图超过 10 集时是否展开全部（默认折叠）
    bool m_episodeCollapseDecided = false;    // 本次进入该视图 / 本书时是否已判定过初始折叠状态
    qint64 m_selectedEpisodeFileId = -1;
    bool m_coverDragging = false;             // 封面横排按住拖动横向浏览
    QPoint m_coverDragStart;
    int m_coverDragStartValue = 0;
    QHash<qint64, QPixmap> m_episodeThumbCache;
    std::function<void()> m_applyEpisodeSelection;   // 原地刷新分集选中样式（不重建卡片，避免闪烁）
    bool m_inReadingList = false;

    // 简介卡片：只读视图 / 编辑视图
    QPushButton *m_editBtn = nullptr;
    QPushButton *m_autofillMetaBtn = nullptr;   // 按文件名补全元数据（直接生效，不弹窗）
    QWidget *m_readView = nullptr;
    QLabel *m_descDisplay = nullptr;
    QWidget *m_editView = nullptr;
    QLabel *m_rawNameHint = nullptr;            // 编辑态：显示原始文件名
    QPushButton *m_useRawNameBtn = nullptr;     // 编辑态：把原始文件名填进标题框
    QLineEdit *m_titleEdit = nullptr;
    QLineEdit *m_authorEdit = nullptr;
    QLineEdit *m_publishedEdit = nullptr;
    QPlainTextEdit *m_descEdit = nullptr;
    QPushButton *m_cancelEditBtn = nullptr;
    QPushButton *m_saveBtn = nullptr;

    // 文件丢失 / 文件与元数据不符提示条（位于封面卡片上方，只有异常时才显示）
    QFrame *m_missingCard = nullptr;
    QLabel *m_missingBadge = nullptr;
    QLabel *m_missingTitle = nullptr;
    QLabel *m_missingPath = nullptr;
    QLabel *m_missingHint = nullptr;
    QPushButton *m_recheckBtn = nullptr;
    QPushButton *m_ignoreMismatchBtn = nullptr;
    QPushButton *m_changeSourceBtn = nullptr;
    bool m_sourceMissing = false;
    bool m_sourceMismatch = false;

    // 别名（搜索时书名 / 别名双向匹配）
    QStringList m_aliases;
    QLabel *m_aliasLabel = nullptr;
    QLineEdit *m_aliasEdit = nullptr;

    // 单本漫画全本缩略图预览
    QFrame *m_previewCard = nullptr;
    QLabel *m_previewSummary = nullptr;
    QWidget *m_previewHost = nullptr;
    QLayout *m_previewLayout = nullptr;
    QPushButton *m_previewMoreBtn = nullptr;
    ComicSeries *m_previewDoc = nullptr;
    int m_previewTotal = 0;
    int m_previewShown = 0;
    bool m_previewLoading = false;
    quint64 m_previewGeneration = 0;
    QThreadPool m_episodeThumbPool;
    QThreadPool m_previewThumbPool;

    // 文件信息区
    QLabel *m_infoType = nullptr;
    QLabel *m_infoFormat = nullptr;
    QLabel *m_infoCount = nullptr;
    QLabel *m_infoSize = nullptr;
    QLabel *m_infoAdded = nullptr;
    QLabel *m_infoRawName = nullptr;
    QLabel *m_infoPath = nullptr;

    // 标签区：默认只显示已选标签；点「添加」才展开常用小池面板
    QLabel *m_tagCountLabel = nullptr;
    QWidget *m_tagsHost = nullptr;
    QLayout *m_tagsLayout = nullptr;
    QPushButton *m_addTagBtn = nullptr;          // 右上角「添加 / 收起」
    QWidget *m_addPanel = nullptr;               // 折叠的添加面板
    QLabel *m_poolTitleLabel = nullptr;
    QWidget *m_poolHost = nullptr;               // 常用小池胶囊宿主
    QLayout *m_poolLayout = nullptr;             // FlowLayout
    QPushButton *m_customRevealBtn = nullptr;    // 「＋ 自定义标签…」
    QWidget *m_customRow = nullptr;              // 点开后出现的自定义输入行
    QLineEdit *m_customEdit = nullptr;
    QPushButton *m_customAddBtn = nullptr;
    QPushButton *m_customCancelBtn = nullptr;

    // 阅读整理区：阅读状态胶囊 + 收藏夹胶囊
    QList<QPushButton *> m_stateButtons;   // 未读 / 在读 / 已读完
    QWidget *m_folderHost = nullptr;
    QLayout *m_folderLayout = nullptr;
};
