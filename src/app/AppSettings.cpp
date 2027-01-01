#include "AppSettings.h"

#include "../data/TagCatalog.h"

#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QString>
#include <algorithm>

namespace {

const QString kTheme = QStringLiteral("appearance/theme");
const QString kAccent = QStringLiteral("appearance/accent");
const QString kUiFontSize = QStringLiteral("appearance/fontSize");
const QString kStartupPage = QStringLiteral("startup/page");
const QString kLastPage = QStringLiteral("ui/lastPage");
const QString kBookDetailMode = QStringLiteral("ui/bookDetailMode");
const QString kUiLanguage = QStringLiteral("ui/language");
const QString kOnboardingDone = QStringLiteral("ui/onboardingDone");
const QString kHighContrast = QStringLiteral("accessibility/highContrast");
const QString kShelfDefaultSort = QStringLiteral("shelf/defaultSort");
const QString kShelfDefaultView = QStringLiteral("shelf/defaultView");
const QString kShelfSidebarCollapsed = QStringLiteral("shelf/sidebarCollapsed");
const QString kComicTagPool = QStringLiteral("ui/tagPoolComic");
const QString kNovelTagPool = QStringLiteral("ui/tagPoolNovel");
const QString kComicCustomTagGroups = QStringLiteral("ui/tagBigPoolCustomComic");
const QString kNovelCustomTagGroups = QStringLiteral("ui/tagBigPoolCustomNovel");
const QString kReadingMode = QStringLiteral("reading/mode");
const QString kComicPageGap = QStringLiteral("reading/pageGap");
const QString kNovelTheme = QStringLiteral("reading/novelTheme");
const QString kNovelFontSize = QStringLiteral("reading/novelFontSize");
const QString kNovelLineHeight = QStringLiteral("reading/novelLineHeight");
const QString kPreloadPages = QStringLiteral("reading/preloadPages");
const QString kReadingBrightness = QStringLiteral("reading/brightness");
const QString kReadingContrast = QStringLiteral("reading/contrast");
const QString kReadingStageBg = QStringLiteral("reading/stageBg");
const QString kAutoTurnSeconds = QStringLiteral("reading/autoTurnSeconds");
const QString kHistoryLimit = QStringLiteral("reading/historyLimit");
const QString kMaxWindows = QStringLiteral("reading/maxWindows");
const QString kFileTransferRule = QStringLiteral("import/fileTransferRule");
const QString kZipEncoding = QStringLiteral("import/zipEncoding");
const QString kImportAutoMetadata = QStringLiteral("import/autoMetadata");
const QString kCoverExtractRule = QStringLiteral("cover/extractRule");
const QString kCoverExtractIndex = QStringLiteral("cover/extractIndex");
const QString kPrivacyMode = QStringLiteral("privacy/mode");
const QString kAppLockSalt = QStringLiteral("privacy/appLockSalt");
const QString kAppLockHash = QStringLiteral("privacy/appLockHash");
const QString kLibraryRoot = QStringLiteral("library/root");
const QString kWindowGeometry = QStringLiteral("window/geometry");
const QString kWindowMaximized = QStringLiteral("window/maximized");

int clampInt(int value, int lo, int hi)
{
    return std::max(lo, std::min(hi, value));
}

double clampDouble(double value, double lo, double hi)
{
    return std::max(lo, std::min(hi, value));
}

// 标签小池按换行分隔保存：键不存在 -> 默认小池；键存在但为空 -> 用户主动清空的小池
QStringList readTagPool(const QSettings *settings, const QString &key, BookType type,
                        const TagCatalog::Groups &customGroups)
{
    if (!settings->contains(key))
        return TagCatalog::defaultSmallPool(type);
    const QStringList raw = settings->value(key).toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return TagCatalog::normalizeSelected(raw, type, customGroups);
}

// 自定义大池按紧凑 JSON 保存；键不存在 / 非法内容都返回空列表（即只有内置大池）
TagCatalog::Groups readCustomTagGroups(const QSettings *settings, const QString &key, BookType type)
{
    if (!settings->contains(key))
        return {};
    return TagCatalog::deserializeCustomGroups(settings->value(key).toString(), type);
}

} // namespace

AppSettings::AppSettings(QObject *parent)
    : QObject(parent)
    , m_settings(new QSettings(this))
{
}

AppSettings::AppSettings(const QString &iniPath, QObject *parent)
    : QObject(parent)
    , m_settings(new QSettings(iniPath, QSettings::IniFormat, this))
{
}

AppSettings::~AppSettings()
{
    if (m_settings)
        m_settings->sync();
}

bool AppSettings::contains(const QString &key) const
{
    return m_settings->contains(key);
}

QVariant AppSettings::rawValue(const QString &key, const QVariant &defaultValue) const
{
    return m_settings->value(key, defaultValue);
}

void AppSettings::remove(const QString &key)
{
    if (!m_settings->contains(key))
        return;
    m_settings->remove(key);
    emit changed(key);
}

void AppSettings::sync()
{
    m_settings->sync();
}

void AppSettings::setRawIfChanged(const QString &key, const QVariant &value)
{
    const QVariant old = m_settings->value(key);
    if (old.isValid() && old == value)
        return;
    // 如果键原本不存在，且新值等于该键的隐式默认值，也直接跳过，避免把默认值写死进配置文件
    m_settings->setValue(key, value);
    emit changed(key);
}

// ---- 外观 ----

QString AppSettings::theme() const
{
    const QString v = m_settings->value(kTheme, QStringLiteral("paper")).toString().trimmed();
    return v.isEmpty() ? QStringLiteral("paper") : v;
}

void AppSettings::setTheme(const QString &theme)
{
    const QString clean = theme.trimmed();
    setRawIfChanged(kTheme, clean.isEmpty() ? QStringLiteral("paper") : clean);
}

QColor AppSettings::accentColor() const
{
    const QColor fallback(QStringLiteral("#9a5f2f"));
    const QVariant raw = m_settings->value(kAccent);
    if (!raw.isValid())
        return fallback;
    const QColor c(raw.toString());
    return c.isValid() ? c : fallback;
}

void AppSettings::setAccentColor(const QColor &color)
{
    if (!color.isValid())
        return;
    setRawIfChanged(kAccent, color.name(QColor::HexRgb));
}

int AppSettings::uiFontSize() const
{
    bool ok = false;
    int v = m_settings->value(kUiFontSize, 14).toInt(&ok);
    if (!ok)
        v = 14;
    return clampInt(v, kMinUiFontSize, kMaxUiFontSize);
}

void AppSettings::setUiFontSize(int px)
{
    setRawIfChanged(kUiFontSize, clampInt(px, kMinUiFontSize, kMaxUiFontSize));
}

// ---- 启动 ----

QString AppSettings::startupPage() const
{
    const QString v = m_settings->value(kStartupPage, QStringLiteral("reading")).toString().trimmed();
    if (v == QLatin1String("reading") || v == QLatin1String("shelf") || v == QLatin1String("last"))
        return v;
    return QStringLiteral("reading");
}

void AppSettings::setStartupPage(const QString &page)
{
    const QString clean = page.trimmed();
    if (clean == QLatin1String("reading") || clean == QLatin1String("shelf") || clean == QLatin1String("last"))
        setRawIfChanged(kStartupPage, clean);
    else
        setRawIfChanged(kStartupPage, QStringLiteral("reading"));
}

// ---- 界面：简介页展示方式 ----

QString AppSettings::lastPage() const
{
    const QString v = m_settings->value(kLastPage, QStringLiteral("reading")).toString().trimmed();
    if (v == QLatin1String("reading") || v == QLatin1String("shelf") || v == QLatin1String("settings"))
        return v;
    return QStringLiteral("reading");
}

void AppSettings::setLastPage(const QString &page)
{
    const QString clean = page.trimmed();
    if (clean == QLatin1String("reading") || clean == QLatin1String("shelf") || clean == QLatin1String("settings"))
        setRawIfChanged(kLastPage, clean);
    else
        setRawIfChanged(kLastPage, QStringLiteral("reading"));
}

void AppSettings::resetAll()
{
    m_settings->clear();
    m_settings->sync();
    emit changed(QString());
}

QString AppSettings::bookDetailMode() const
{
    const QString v = m_settings->value(kBookDetailMode, QStringLiteral("page")).toString().trimmed();
    if (v == QLatin1String("page") || v == QLatin1String("popup") || v == QLatin1String("sidebar"))
        return v;
    return QStringLiteral("page");
}

void AppSettings::setBookDetailMode(const QString &mode)
{
    const QString clean = mode.trimmed();
    if (clean == QLatin1String("page") || clean == QLatin1String("popup") || clean == QLatin1String("sidebar"))
        setRawIfChanged(kBookDetailMode, clean);
    else
        setRawIfChanged(kBookDetailMode, QStringLiteral("page"));
}

QString AppSettings::uiLanguage() const
{
    const QString v = m_settings->value(kUiLanguage, QStringLiteral("zh-Hans")).toString().trimmed();
    if (v == QLatin1String("zh-Hant") || v == QLatin1String("traditional") || v == QLatin1String("trad"))
        return QStringLiteral("zh-Hant");
    return QStringLiteral("zh-Hans");
}

void AppSettings::setUiLanguage(const QString &language)
{
    const QString clean = language.trimmed();
    const QString v = (clean == QLatin1String("zh-Hant") || clean == QLatin1String("traditional")
                       || clean == QLatin1String("trad"))
            ? QStringLiteral("zh-Hant")
            : QStringLiteral("zh-Hans");
    setRawIfChanged(kUiLanguage, v);
}

bool AppSettings::onboardingDone() const
{
    return m_settings->value(kOnboardingDone, false).toBool();
}

void AppSettings::setOnboardingDone(bool done)
{
    setRawIfChanged(kOnboardingDone, done);
}

bool AppSettings::highContrast() const
{
    return m_settings->value(kHighContrast, false).toBool();
}

void AppSettings::setHighContrast(bool enabled)
{
    setRawIfChanged(kHighContrast, enabled);
}

// ---- 界面：书架默认视图 / 默认排序 ----

namespace {

bool isValidShelfSort(const QString &v)
{
    return v == QLatin1String("updated") || v == QLatin1String("created")
        || v == QLatin1String("title") || v == QLatin1String("published")
        || v == QLatin1String("favorite") || v == QLatin1String("lastread")
        || v == QLatin1String("readcount") || v == QLatin1String("filesize");
}

} // namespace

QString AppSettings::shelfDefaultSort() const
{
    const QString v = m_settings->value(kShelfDefaultSort, QStringLiteral("updated")).toString().trimmed();
    return isValidShelfSort(v) ? v : QStringLiteral("updated");
}

void AppSettings::setShelfDefaultSort(const QString &sort)
{
    const QString clean = sort.trimmed();
    setRawIfChanged(kShelfDefaultSort, isValidShelfSort(clean) ? clean : QStringLiteral("updated"));
}

QString AppSettings::shelfDefaultView() const
{
    const QString v = m_settings->value(kShelfDefaultView, QStringLiteral("grid")).toString().trimmed();
    return (v == QLatin1String("list")) ? v : QStringLiteral("grid");
}

void AppSettings::setShelfDefaultView(const QString &view)
{
    const QString clean = view.trimmed();
    setRawIfChanged(kShelfDefaultView, clean == QLatin1String("list") ? clean : QStringLiteral("grid"));
}

bool AppSettings::shelfSidebarCollapsed() const
{
    return m_settings->value(kShelfSidebarCollapsed, false).toBool();
}

void AppSettings::setShelfSidebarCollapsed(bool collapsed)
{
    setRawIfChanged(kShelfSidebarCollapsed, collapsed);
}

// ---- 界面：标签大池自定义分组 / 标签 ----

TagCatalog::Groups AppSettings::comicCustomTagGroups() const
{
    return readCustomTagGroups(m_settings, kComicCustomTagGroups, BookType::Comic);
}

void AppSettings::setComicCustomTagGroups(const TagCatalog::Groups &groups)
{
    const TagCatalog::Groups normalized = TagCatalog::normalizeCustomGroups(groups, BookType::Comic);
    if (normalized.isEmpty()) {
        if (m_settings->contains(kComicCustomTagGroups))
            remove(kComicCustomTagGroups);   // 回到“没有自定义内容”的默认状态
    } else {
        setRawIfChanged(kComicCustomTagGroups, TagCatalog::serializeCustomGroups(normalized));
    }
    // 自定义大池变了：小池里可能还有刚被删掉的自定义标签，顺手归一清理
    if (m_settings->contains(kComicTagPool)) {
        const QStringList stored = m_settings->value(kComicTagPool).toString()
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QStringList cleaned = TagCatalog::normalizeSelected(stored, BookType::Comic, normalized);
        if (cleaned != stored)
            setComicTagPool(cleaned);
    }
}

TagCatalog::Groups AppSettings::novelCustomTagGroups() const
{
    return readCustomTagGroups(m_settings, kNovelCustomTagGroups, BookType::Novel);
}

void AppSettings::setNovelCustomTagGroups(const TagCatalog::Groups &groups)
{
    const TagCatalog::Groups normalized = TagCatalog::normalizeCustomGroups(groups, BookType::Novel);
    if (normalized.isEmpty()) {
        if (m_settings->contains(kNovelCustomTagGroups))
            remove(kNovelCustomTagGroups);
    } else {
        setRawIfChanged(kNovelCustomTagGroups, TagCatalog::serializeCustomGroups(normalized));
    }
    if (m_settings->contains(kNovelTagPool)) {
        const QStringList stored = m_settings->value(kNovelTagPool).toString()
                .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QStringList cleaned = TagCatalog::normalizeSelected(stored, BookType::Novel, normalized);
        if (cleaned != stored)
            setNovelTagPool(cleaned);
    }
}

// ---- 界面：简介页固定标签小池 ----

QStringList AppSettings::comicTagPool() const
{
    return readTagPool(m_settings, kComicTagPool, BookType::Comic, comicCustomTagGroups());
}

void AppSettings::setComicTagPool(const QStringList &tags)
{
    const QStringList normalized = TagCatalog::normalizeSelected(tags, BookType::Comic, comicCustomTagGroups());
    if (!m_settings->contains(kComicTagPool)
            && normalized == TagCatalog::defaultSmallPool(BookType::Comic)) {
        return;   // 还没配置过、设置的又正好是默认值：不落盘
    }
    setRawIfChanged(kComicTagPool, normalized.join(QLatin1Char('\n')));
}

QStringList AppSettings::novelTagPool() const
{
    return readTagPool(m_settings, kNovelTagPool, BookType::Novel, novelCustomTagGroups());
}

void AppSettings::setNovelTagPool(const QStringList &tags)
{
    const QStringList normalized = TagCatalog::normalizeSelected(tags, BookType::Novel, novelCustomTagGroups());
    if (!m_settings->contains(kNovelTagPool)
            && normalized == TagCatalog::defaultSmallPool(BookType::Novel)) {
        return;
    }
    setRawIfChanged(kNovelTagPool, normalized.join(QLatin1Char('\n')));
}

// ---- 阅读 ----

QString AppSettings::readingMode() const
{
    const QString v = m_settings->value(kReadingMode, QStringLiteral("single")).toString().trimmed();
    if (v == QLatin1String("single") || v == QLatin1String("double") || v == QLatin1String("scroll"))
        return v;
    return QStringLiteral("single");
}

void AppSettings::setReadingMode(const QString &mode)
{
    const QString clean = mode.trimmed();
    const QString normalized = (clean == QLatin1String("double") || clean == QLatin1String("scroll"))
            ? clean : QStringLiteral("single");
    setRawIfChanged(kReadingMode, normalized);
}

int AppSettings::comicPageGap() const
{
    bool ok = false;
    int v = m_settings->value(kComicPageGap, 0).toInt(&ok);
    if (!ok)
        v = 0;
    return clampInt(v, kMinComicPageGap, kMaxComicPageGap);
}

void AppSettings::setComicPageGap(int px)
{
    setRawIfChanged(kComicPageGap, clampInt(px, kMinComicPageGap, kMaxComicPageGap));
}

int AppSettings::readingBrightness() const
{
    bool ok = false;
    int v = m_settings->value(kReadingBrightness, 100).toInt(&ok);
    if (!ok)
        v = 100;
    return clampInt(v, kMinReadingBrightness, kMaxReadingBrightness);
}

void AppSettings::setReadingBrightness(int percent)
{
    setRawIfChanged(kReadingBrightness, clampInt(percent, kMinReadingBrightness, kMaxReadingBrightness));
}

int AppSettings::readingContrast() const
{
    bool ok = false;
    int v = m_settings->value(kReadingContrast, 100).toInt(&ok);
    if (!ok)
        v = 100;
    return clampInt(v, kMinReadingContrast, kMaxReadingContrast);
}

void AppSettings::setReadingContrast(int percent)
{
    setRawIfChanged(kReadingContrast, clampInt(percent, kMinReadingContrast, kMaxReadingContrast));
}

QColor AppSettings::readingStageBg() const
{
    const QColor fallback(0x2b, 0x27, 0x23);
    const QVariant raw = m_settings->value(kReadingStageBg);
    if (!raw.isValid())
        return fallback;
    const QColor c(raw.toString());
    return c.isValid() ? c : fallback;
}

void AppSettings::setReadingStageBg(const QColor &color)
{
    if (!color.isValid())
        return;
    setRawIfChanged(kReadingStageBg, color.name(QColor::HexRgb));
}

int AppSettings::autoTurnSeconds() const
{
    bool ok = false;
    int v = m_settings->value(kAutoTurnSeconds, 0).toInt(&ok);
    if (!ok)
        v = 0;
    return (v == 3 || v == 5 || v == 10) ? v : 0;
}

void AppSettings::setAutoTurnSeconds(int seconds)
{
    const int normalized = (seconds == 3 || seconds == 5 || seconds == 10) ? seconds : 0;
    setRawIfChanged(kAutoTurnSeconds, normalized);
}

QString AppSettings::novelTheme() const
{
    const QString v = m_settings->value(kNovelTheme, QStringLiteral("paper")).toString().trimmed();
    if (v == QLatin1String("paper") || v == QLatin1String("sepia") || v == QLatin1String("night"))
        return v;
    return QStringLiteral("paper");
}

void AppSettings::setNovelTheme(const QString &theme)
{
    const QString clean = theme.trimmed();
    const QString normalized = (clean == QLatin1String("sepia") || clean == QLatin1String("night"))
            ? clean : QStringLiteral("paper");
    setRawIfChanged(kNovelTheme, normalized);
}

int AppSettings::novelFontSize() const
{
    bool ok = false;
    int v = m_settings->value(kNovelFontSize, 18).toInt(&ok);
    if (!ok)
        v = 18;
    return clampInt(v, kMinNovelFontSize, kMaxNovelFontSize);
}

void AppSettings::setNovelFontSize(int px)
{
    setRawIfChanged(kNovelFontSize, clampInt(px, kMinNovelFontSize, kMaxNovelFontSize));
}

double AppSettings::novelLineHeight() const
{
    bool ok = false;
    double v = m_settings->value(kNovelLineHeight, 1.8).toDouble(&ok);
    if (!ok)
        v = 1.8;
    return clampDouble(v, kMinLineHeight, kMaxLineHeight);
}

void AppSettings::setNovelLineHeight(double factor)
{
    // 保留两位小数，避免浮点误差反复触发 changed
    const double v = clampDouble(factor, kMinLineHeight, kMaxLineHeight);
    const double rounded = qRound(v * 100.0) / 100.0;
    const double old = novelLineHeight();
    if (m_settings->contains(kNovelLineHeight) && qFuzzyCompare(old, rounded))
        return;
    m_settings->setValue(kNovelLineHeight, rounded);
    emit changed(kNovelLineHeight);
}

int AppSettings::preloadPages() const
{
    bool ok = false;
    int v = m_settings->value(kPreloadPages, 4).toInt(&ok);
    if (!ok)
        v = 4;
    return clampInt(v, kMinPreloadPages, kMaxPreloadPages);
}

void AppSettings::setPreloadPages(int pages)
{
    setRawIfChanged(kPreloadPages, clampInt(pages, kMinPreloadPages, kMaxPreloadPages));
}

int AppSettings::historyLimit() const
{
    bool ok = false;
    int v = m_settings->value(kHistoryLimit, 1000).toInt(&ok);
    if (!ok)
        v = 1000;
    return clampInt(v, kMinHistoryLimit, kMaxHistoryLimit);
}

void AppSettings::setHistoryLimit(int limit)
{
    setRawIfChanged(kHistoryLimit, clampInt(limit, kMinHistoryLimit, kMaxHistoryLimit));
}

int AppSettings::maxWindows() const
{
    bool ok = false;
    int v = m_settings->value(kMaxWindows, 1).toInt(&ok);
    if (!ok)
        v = 1;
    return clampInt(v, kMinMaxWindows, kMaxMaxWindows);
}

void AppSettings::setMaxWindows(int count)
{
    setRawIfChanged(kMaxWindows, clampInt(count, kMinMaxWindows, kMaxMaxWindows));
}

// ---- 导入 ----

QString AppSettings::fileTransferRule() const
{
    const QString v = m_settings->value(kFileTransferRule, QStringLiteral("copy")).toString().trimmed().toLower();
    if (v == QLatin1String("copy") || v == QLatin1String("move") || v == QLatin1String("link"))
        return v;
    return QStringLiteral("copy");
}

void AppSettings::setFileTransferRule(const QString &rule)
{
    const QString clean = rule.trimmed().toLower();
    const QString v = (clean == QLatin1String("move") || clean == QLatin1String("link"))
            ? clean : QStringLiteral("copy");
    setRawIfChanged(kFileTransferRule, v);
}

QString AppSettings::zipEncoding() const
{
    const QString v = m_settings->value(kZipEncoding, QStringLiteral("auto")).toString().trimmed();
    return v.isEmpty() ? QStringLiteral("auto") : v;
}

void AppSettings::setZipEncoding(const QString &encoding)
{
    const QString clean = encoding.trimmed();
    setRawIfChanged(kZipEncoding, clean.isEmpty() ? QStringLiteral("auto") : clean);
}

bool AppSettings::importAutoMetadata() const
{
    return m_settings->value(kImportAutoMetadata, true).toBool();
}

void AppSettings::setImportAutoMetadata(bool enabled)
{
    setRawIfChanged(kImportAutoMetadata, enabled);
}

// ---- 封面提取 ----

QString AppSettings::coverExtractRule() const
{
    const QString v = m_settings->value(kCoverExtractRule, QStringLiteral("first")).toString().trimmed().toLower();
    if (v == QLatin1String("index") || v == QLatin1String("manual"))
        return v;
    return QStringLiteral("first");
}

void AppSettings::setCoverExtractRule(const QString &rule)
{
    const QString clean = rule.trimmed().toLower();
    const QString v = (clean == QLatin1String("index") || clean == QLatin1String("manual"))
            ? clean : QStringLiteral("first");
    setRawIfChanged(kCoverExtractRule, v);
}

int AppSettings::coverExtractIndex() const
{
    return clampInt(m_settings->value(kCoverExtractIndex, 1).toInt(), 1, 999);
}

void AppSettings::setCoverExtractIndex(int index)
{
    setRawIfChanged(kCoverExtractIndex, clampInt(index, 1, 999));
}

// ---- 隐私 ----

bool AppSettings::privacyMode() const
{
    return m_settings->value(kPrivacyMode, false).toBool();
}

void AppSettings::setPrivacyMode(bool enabled)
{
    setRawIfChanged(kPrivacyMode, enabled);
}

namespace {

QString deriveAppPasswordHash(const QString &saltHex, const QString &password)
{
    QByteArray h = (saltHex + QLatin1Char(':') + password).toUtf8();
    const QByteArray saltBytes = QByteArray::fromHex(saltHex.toLatin1());
    for (int i = 0; i < 12000; ++i)
        h = QCryptographicHash::hash(h + saltBytes, QCryptographicHash::Sha256);
    return QString::fromLatin1(h.toHex());
}

} // namespace

bool AppSettings::hasAppPassword() const
{
    const QString salt = m_settings->value(kAppLockSalt).toString();
    const QString hash = m_settings->value(kAppLockHash).toString();
    return salt.size() >= 16 && hash.size() == 64;
}

bool AppSettings::verifyAppPassword(const QString &password) const
{
    if (!hasAppPassword() || password.isEmpty())
        return false;
    const QString salt = m_settings->value(kAppLockSalt).toString();
    const QString stored = m_settings->value(kAppLockHash).toString();
    // 固定耗时比较，避免逐字节提前返回泄露前缀信息
    const QString calc = deriveAppPasswordHash(salt, password);
    int diff = 0;
    for (int i = 0; i < calc.size(); ++i)
        diff |= calc.at(i).unicode() ^ stored.at(i).unicode();
    return diff == 0;
}

void AppSettings::setAppPassword(const QString &password)
{
    if (password.isEmpty())
        return;
    QByteArray salt;
    salt.reserve(16);
    for (int i = 0; i < 16; ++i)
        salt.append(char(QRandomGenerator::global()->bounded(256)));
    const QString saltHex = QString::fromLatin1(salt.toHex());
    const QString hash = deriveAppPasswordHash(saltHex, password);
    m_settings->setValue(kAppLockSalt, saltHex);
    m_settings->setValue(kAppLockHash, hash);
    emit changed(kAppLockHash);
}

void AppSettings::clearAppPassword()
{
    if (!m_settings->contains(kAppLockSalt) && !m_settings->contains(kAppLockHash))
        return;
    m_settings->remove(kAppLockSalt);
    m_settings->remove(kAppLockHash);
    emit changed(kAppLockHash);
}

// ---- 书库位置 ----

QString AppSettings::libraryRoot() const
{
    return m_settings->value(kLibraryRoot, QString()).toString().trimmed();
}

void AppSettings::setLibraryRoot(const QString &path)
{
    setRawIfChanged(kLibraryRoot, path.trimmed());
}

// ---- 窗口 ----

QRect AppSettings::windowGeometry() const
{
    return m_settings->value(kWindowGeometry, QRect()).toRect();
}

void AppSettings::setWindowGeometry(const QRect &rect)
{
    setRawIfChanged(kWindowGeometry, rect);
}

bool AppSettings::windowMaximized() const
{
    return m_settings->value(kWindowMaximized, false).toBool();
}

void AppSettings::setWindowMaximized(bool maximized)
{
    setRawIfChanged(kWindowMaximized, maximized);
}
