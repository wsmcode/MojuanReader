#pragma once

#include "../data/TagCatalog.h"

#include <QColor>
#include <QObject>
#include <QRect>
#include <QSettings>
#include <QString>
#include <QStringList>

/**
 * 应用偏好设置（QSettings 封装）。
 *
 * 为什么要包一层：
 *  - 所有键名集中在这里，避免各页面手写字符串“拼错不报错”
 *  - 每个设置项都有默认值与合法范围（例如历史记录上限 100~10000）
 *  - 写入后统一 emit changed(key)，需要的界面/模块监听即可
 *
 * 存储位置：
 *  - 默认构造：QSettings 原生位置（Windows 为注册表 HKCU\Software\Mojuan\MojuanReader）
 *  - QString 构造：指定的 .ini 文件（测试用，隔离且不污染真实配置）
 *
 * 注意：这里只放“应用级偏好”，书库数据（条目/进度/历史事件等）在 SQLite 里。
 * 以后若接入账号密码等敏感信息，走系统凭据加密，不直接写 QSettings。
 */
class AppSettings : public QObject
{
    Q_OBJECT

public:
    // 合法范围常量（测试与界面都可以引用）
    static constexpr int kMinUiFontSize = 10;
    static constexpr int kMaxUiFontSize = 28;
    static constexpr int kMinNovelFontSize = 12;
    static constexpr int kMaxNovelFontSize = 36;
    static constexpr double kMinLineHeight = 1.2;
    static constexpr double kMaxLineHeight = 3.0;
    static constexpr int kMinPreloadPages = 1;
    static constexpr int kMaxPreloadPages = 20;
    static constexpr int kMinHistoryLimit = 100;
    static constexpr int kMaxHistoryLimit = 10000;
    static constexpr int kMinMaxWindows = 1;
    static constexpr int kMaxMaxWindows = 5;
    static constexpr int kMinComicPageGap = 0;
    static constexpr int kMaxComicPageGap = 40;
    static constexpr int kMinReadingBrightness = 50;
    static constexpr int kMaxReadingBrightness = 150;
    static constexpr int kMinReadingContrast = 50;
    static constexpr int kMaxReadingContrast = 150;

    explicit AppSettings(QObject *parent = nullptr);
    explicit AppSettings(const QString &iniPath, QObject *parent = nullptr);
    ~AppSettings() override;

    // 通用
    bool contains(const QString &key) const;
    QVariant rawValue(const QString &key, const QVariant &defaultValue = QVariant()) const;
    void remove(const QString &key);
    void sync();
    void resetAll();                             // 测试用：清空全部应用设置并回到默认（不动书库里的书 / 进度 / 历史）

    // ---- 外观 ----
    QString theme() const;                       // 默认 "paper"
    void setTheme(const QString &theme);
    QColor accentColor() const;                  // 默认赭石棕 #9a5f2f
    void setAccentColor(const QColor &color);
    int uiFontSize() const;                      // 默认 14，范围 10~28
    void setUiFontSize(int px);

    // ---- 启动 ----
    QString startupPage() const;                 // 默认 "reading"，可选 reading / shelf / last
    void setStartupPage(const QString &page);
    QString lastPage() const;                    // 上次停留的主页面：reading / shelf / settings（启动时打开 = "last" 时用）
    void setLastPage(const QString &page);

    // ---- 界面：简介页展示方式 ----
    // 默认 "page"（当前页），可选 page / popup / sidebar。
    // 目前界面只实现了 page，另外两项先允许持久化，等后续步骤补上界面。
    QString bookDetailMode() const;
    void setBookDetailMode(const QString &mode);

    // ---- 界面语言（简体 / 繁体）----
    // "zh-Hans"（默认）或 "zh-Hant"；切换后重启生效。
    QString uiLanguage() const;
    void setUiLanguage(const QString &language);

    // ---- 新手引导 ----
    bool onboardingDone() const;                 // 默认 false，首次启动显示一次引导
    void setOnboardingDone(bool done);

    // ---- 无障碍：高对比度 ----
    bool highContrast() const;                   // 默认 false
    void setHighContrast(bool enabled);

    // ---- 界面：书架默认视图 / 默认排序 ----
    // defaultSort：updated / created / title / published / favorite / lastread / readcount / filesize
    // defaultView：grid / list
    QString shelfDefaultSort() const;
    void setShelfDefaultSort(const QString &sort);
    QString shelfDefaultView() const;
    void setShelfDefaultView(const QString &view);
    bool shelfSidebarCollapsed() const;          // 侧栏收起成竖条（默认 false）
    void setShelfSidebarCollapsed(bool collapsed);

    // ---- 界面：标签大池的自定义分组 / 标签 ----
    // 漫画 / 小说各一套，只存用户追加的自定义分组（可带自定义标签）；内置大池保持只读。
    // 键不存在 = 没有自定义内容；写入前 normalizeCustomGroups()；清空自定义内容时直接移除键。
    // 修改后会同步清理固定小池里已不存在于大池的标签。
    TagCatalog::Groups comicCustomTagGroups() const;
    void setComicCustomTagGroups(const TagCatalog::Groups &groups);
    TagCatalog::Groups novelCustomTagGroups() const;
    void setNovelCustomTagGroups(const TagCatalog::Groups &groups);

    // ---- 界面：简介页「添加」时显示的固定标签小池 ----
    // 漫画 / 小说各一套，内容只能来自“内置大池 + 自定义大池”；键不存在时使用 TagCatalog::defaultSmallPool()。
    // 允许用户把小池清空（空列表会按已配置保存，与“还没配置过”区分）。
    QStringList comicTagPool() const;
    void setComicTagPool(const QStringList &tags);
    QStringList novelTagPool() const;
    void setNovelTagPool(const QStringList &tags);

    // ---- 阅读 ----
    QString readingMode() const;                 // 漫画阅读模式：默认 "single"，可选 single / double / scroll（新书的默认值；每本书可单独记忆）
    void setReadingMode(const QString &mode);
    int comicPageGap() const;                    // 漫画双页 / 卷轴页间距（逻辑像素）：默认 0，范围 0~40
    void setComicPageGap(int px);
    QString novelTheme() const;                  // 小说阅读主题：默认 "paper"，可选 paper / sepia / night
    void setNovelTheme(const QString &theme);
    int novelFontSize() const;                   // 默认 18，范围 12~36
    void setNovelFontSize(int px);
    double novelLineHeight() const;              // 默认 1.8，范围 1.2~3.0
    void setNovelLineHeight(double factor);
    int preloadPages() const;                    // 默认 4，范围 1~20
    void setPreloadPages(int pages);
    int readingBrightness() const;               // 阅读亮度百分比：默认 100，范围 50~150
    void setReadingBrightness(int percent);
    int readingContrast() const;                 // 阅读对比度百分比：默认 100，范围 50~150
    void setReadingContrast(int percent);
    QColor readingStageBg() const;               // 漫画阅读底色：默认暖墨 #2b2723
    void setReadingStageBg(const QColor &color);
    int autoTurnSeconds() const;                 // 自动翻页间隔：0 关闭，可选 3 / 5 / 10 秒
    void setAutoTurnSeconds(int seconds);
    int historyLimit() const;                    // 默认 1000，范围 100~10000
    void setHistoryLimit(int limit);
    int maxWindows() const;                      // 默认 1，范围 1~5
    void setMaxWindows(int count);

    // ---- 导入 ----
    QString fileTransferRule() const;            // 默认 "copy"，可选 copy / move / link
    void setFileTransferRule(const QString &rule);
    QString zipEncoding() const;                 // 默认 "auto"，可选 auto / gbk / utf-8 等
    void setZipEncoding(const QString &encoding);
    bool importAutoMetadata() const;             // 导入时按文件名自动补全标题 / 作者 / 出版年份，默认 true
    void setImportAutoMetadata(bool enabled);

    // ---- 封面提取规则（导入漫画时使用） ----
    QString coverExtractRule() const;            // 默认 "first"，可选 first / index / manual
    void setCoverExtractRule(const QString &rule);
    int coverExtractIndex() const;               // 指定位置（第几张，1 起），默认 1，范围 1~999
    void setCoverExtractIndex(int index);

    // ---- 隐私 ----
    bool privacyMode() const;                    // 默认 false
    void setPrivacyMode(bool enabled);

    // ---- 应用密码（应用锁） ----
    // 只保存随机盐 + 多轮 SHA-256 哈希，不保存明文；密码至少 4 位由设置界面校验。
    bool hasAppPassword() const;
    bool verifyAppPassword(const QString &password) const;
    void setAppPassword(const QString &password);
    void clearAppPassword();

    // ---- 书库位置（为空表示用户还没在首次启动弹窗里选过） ----
    QString libraryRoot() const;
    void setLibraryRoot(const QString &path);

    // ---- 窗口状态（键名沿用旧版，兼容已保存的配置） ----
    QRect windowGeometry() const;                // 默认 QRect()
    void setWindowGeometry(const QRect &rect);
    bool windowMaximized() const;                // 默认 false
    void setWindowMaximized(bool maximized);

signals:
    void changed(const QString &key);

private:
    void setRawIfChanged(const QString &key, const QVariant &value);

    QSettings *m_settings = nullptr;
};
