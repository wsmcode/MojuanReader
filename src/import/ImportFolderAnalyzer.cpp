#include "ImportFolderAnalyzer.h"

#include "ArchiveExtract.h"
#include "ZipArchive.h"

#include "../reading/NovelDocument.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace {

struct ScanResult
{
    QList<FolderImportItem> items;
    QStringList skippedNames;
    int skippedCount = 0;
    bool hasArchives = false;
};

bool isArchiveSuffix(const QString &suffix)
{
    return suffix == QLatin1String("zip") || suffix == QLatin1String("cbz")
            || suffix == QLatin1String("rar") || suffix == QLatin1String("cbr")
            || suffix == QLatin1String("7z");
}

bool isImageSuffix(const QString &suffix)
{
    return suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg")
            || suffix == QLatin1String("png") || suffix == QLatin1String("webp")
            || suffix == QLatin1String("bmp") || suffix == QLatin1String("gif");
}

QString cleanAbsolute(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QString displayNameOf(const QFileInfo &info)
{
    const QString name = info.isDir() ? info.fileName() : info.completeBaseName();
    return name.trimmed().isEmpty() ? info.fileName() : name.trimmed();
}

QString groupNameFor(const QString &rootPath, const QString &path)
{
    const QString rel = QDir::fromNativeSeparators(QDir(rootPath).relativeFilePath(path));
    if (rel.isEmpty() || rel == QLatin1String("."))
        return QString();
    const int slash = rel.indexOf(QLatin1Char('/'));
    return slash > 0 ? rel.left(slash) : QString();
}

QString relPathFor(const QString &rootPath, const QString &path)
{
    const QString rel = QDir::fromNativeSeparators(QDir(rootPath).relativeFilePath(path));
    return rel.isEmpty() ? QStringLiteral(".") : rel;
}

int countImagesInDir(const QString &dirPath)
{
    const QDir dir(dirPath);
    int count = 0;
    QDirIterator it(dirPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString abs = it.next();
        const QString rel = QDir::fromNativeSeparators(dir.relativeFilePath(abs));
        if (ZipArchive::isIgnoredPath(rel))
            continue;
        if (ZipArchive::isImageName(rel) || isImageSuffix(QFileInfo(abs).suffix().toLower()))
            ++count;
    }
    return count;
}

bool inspectArchiveItem(const QString &path, const QString &relPath, const QFileInfo &info,
                        const QString &zipEncoding, FolderImportItem *item, QString *skipReason)
{
    const QString ext = info.suffix().toLower();
    item->path = cleanAbsolute(path);
    item->relPath = relPath;
    item->displayName = displayNameOf(info);
    item->bookType = BookType::Comic;
    item->format = ext.toUpper();
    item->note.clear();
    item->unitCount = 0;

    if (ext == QLatin1String("zip") || ext == QLatin1String("cbz")) {
        ZipArchive archive;
        QString error;
        if (!archive.open(path, zipEncoding, &error)) {
            if (skipReason)
                *skipReason = QStringLiteral("无法读取");
            return false;
        }
        const QList<ZipArchive::Entry> pages = archive.imageEntries();
        if (pages.isEmpty()) {
            if (skipReason)
                *skipReason = QStringLiteral("包内没有图片");
            return false;
        }
        item->kind = ext == QLatin1String("cbz") ? FileKind::Cbz : FileKind::Zip;
        item->unitCount = int(pages.size());
        const bool nested = archive.hasNestedArchive();
        item->episodeCapable = !nested;
        if (nested)
            item->note = QStringLiteral("含嵌套压缩包");
        return true;
    }

    // RAR / CBR / 7Z：导入时会自动解压，分析阶段不展开，页数标为待解压
    item->kind = FileKind::Other;
    item->episodeCapable = false;
    item->note = QStringLiteral("导入时自动解压");
    return true;
}

bool inspectTxtItem(const QString &path, const QString &relPath, const QFileInfo &info,
                    FolderImportItem *item, QString *skipReason)
{
    QString error;
    const QString text = NovelDocument::readTextFile(path, &error);
    if (text.trimmed().isEmpty()) {
        if (skipReason)
            *skipReason = error.isEmpty() ? QStringLiteral("文本为空") : QStringLiteral("无法读取");
        return false;
    }
    QStringList titles;
    QStringList bodies;
    NovelDocument::splitChapters(text, &titles, &bodies);
    if (titles.isEmpty()) {
        if (skipReason)
            *skipReason = QStringLiteral("没有可导入章节");
        return false;
    }
    item->path = cleanAbsolute(path);
    item->relPath = relPath;
    item->displayName = displayNameOf(info);
    item->bookType = BookType::Novel;
    item->kind = FileKind::Txt;
    item->format = QStringLiteral("TXT");
    item->unitCount = int(titles.size());
    item->episodeCapable = false;
    item->note.clear();
    return true;
}

FolderImportItem makeImageFolderItem(const QString &rootPath, const QString &dirPath)
{
    FolderImportItem item;
    item.path = cleanAbsolute(dirPath);
    item.relPath = relPathFor(rootPath, item.path);
    const QFileInfo info(item.path);
    item.displayName = displayNameOf(info);
    item.groupName = groupNameFor(rootPath, item.path);
    item.bookType = BookType::Comic;
    item.kind = FileKind::Folder;
    item.format = QStringLiteral("文件夹");
    item.unitCount = countImagesInDir(item.path);
    item.episodeCapable = true;
    return item;
}

ScanResult scanDirectory(const QString &rootPath, const QString &dirPath, const QString &zipEncoding)
{
    ScanResult result;
    QDir dir(dirPath);
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
                                                    QDir::Name);

    QList<FolderImportItem> localItems;
    QStringList childDirs;
    bool hasDirectImages = false;
    bool localHasArchives = false;

    for (const QFileInfo &info : entries) {
        const QString abs = cleanAbsolute(info.absoluteFilePath());
        const QString rel = relPathFor(rootPath, abs);
        if (ZipArchive::isIgnoredPath(rel))
            continue;
        if (info.isSymLink())
            continue;
        if (info.isDir()) {
            childDirs.append(abs);
            continue;
        }

        const QString nameLower = info.fileName().toLower();
        if (nameLower == QLatin1String("thumbs.db") || nameLower == QLatin1String("desktop.ini"))
            continue;

        const QString ext = info.suffix().toLower();
        if (isArchiveSuffix(ext)) {
            localHasArchives = true;
            FolderImportItem item;
            QString reason;
            if (inspectArchiveItem(abs, rel, info, zipEncoding, &item, &reason)) {
                item.groupName = groupNameFor(rootPath, item.path);
                localItems.append(item);
            } else {
                ++result.skippedCount;
                result.skippedNames.append(rel + QStringLiteral("（") + reason + QStringLiteral("）"));
            }
            continue;
        }
        if (ext == QLatin1String("txt")) {
            FolderImportItem item;
            QString reason;
            if (inspectTxtItem(abs, rel, info, &item, &reason)) {
                item.groupName = groupNameFor(rootPath, item.path);
                localItems.append(item);
            } else {
                ++result.skippedCount;
                result.skippedNames.append(rel + QStringLiteral("（") + reason + QStringLiteral("）"));
            }
            continue;
        }
        if (isImageSuffix(ext)) {
            hasDirectImages = true;
            continue;
        }
        // 其他类型（epub / pdf / nfo 等）先记入跳过，图片文件夹场景下面会按整包忽略
        ++result.skippedCount;
        result.skippedNames.append(rel);
    }

    // 先递归子目录，得到子树的压缩包 / 分集项
    ScanResult childMerged;
    bool hasArchivesInTree = localHasArchives;
    for (const QString &childDir : childDirs) {
        const QString rel = relPathFor(rootPath, childDir);
        if (ZipArchive::isIgnoredPath(rel))
            continue;
        const ScanResult child = scanDirectory(rootPath, childDir, zipEncoding);
        hasArchivesInTree = hasArchivesInTree || child.hasArchives;
        childMerged.items.append(child.items);
        childMerged.skippedCount += child.skippedCount;
        childMerged.skippedNames.append(child.skippedNames);
    }

    // 目录本身带散图，且整棵子树没有漫画压缩包：按一个漫画文件夹处理（与 ImportService 一致）
    // 旁边的 txt / 说明文件按附件忽略，不拆成小说。
    if (hasDirectImages && !hasArchivesInTree) {
        ScanResult folderResult;
        const int images = countImagesInDir(dirPath);
        if (images > 0) {
            folderResult.items.append(makeImageFolderItem(rootPath, dirPath));
            return folderResult;
        }
        // 空目录 / 图片数量异常：退回结构化结果（只保留子目录扫描结果）
    }

    result.hasArchives = hasArchivesInTree;
    result.items = localItems;
    result.items.append(childMerged.items);
    result.skippedCount += childMerged.skippedCount;
    result.skippedNames += childMerged.skippedNames;

    std::sort(result.items.begin(), result.items.end(),
              [](const FolderImportItem &a, const FolderImportItem &b) {
                  return ZipArchive::naturalLess(a.relPath, b.relPath);
              });
    return result;
}

QString strippedEpisodePrefix(const QString &name)
{
    static const QRegularExpression trailingIndex(
            QStringLiteral("(?i)[\\s_\\-.·]*(?:第\\s*)?(?:(?:e|ep|episode|ch|chapter|vol|volume|no)\\.?\\s*)?\\d{1,4}\\s*(?:话|話|集|卷|章)?\\s*$"));
    QString out = name;
    out.remove(trailingIndex);
    return out.trimmed();
}

bool hasEpisodeMarker(const QString &name)
{
    static const QRegularExpression marker(
            QStringLiteral("(?i)(?:^|[\\s_\\-.])(?:e|ep|episode|ch|chapter|vol|volume|no|第)\\s*\\d{1,4}|\\d+\\s*(?:话|話|集|卷|章)"));
    return marker.match(name).hasMatch();
}

} // namespace

int FolderImportAnalysis::comicCount() const
{
    int n = 0;
    for (const FolderImportItem &item : items) {
        if (item.bookType == BookType::Comic)
            ++n;
    }
    return n;
}

int FolderImportAnalysis::novelCount() const
{
    int n = 0;
    for (const FolderImportItem &item : items) {
        if (item.bookType == BookType::Novel)
            ++n;
    }
    return n;
}

int FolderImportAnalysis::totalComicPages() const
{
    int n = 0;
    for (const FolderImportItem &item : items) {
        if (item.bookType == BookType::Comic)
            n += item.unitCount;
    }
    return n;
}

int FolderImportAnalysis::totalNovelChapters() const
{
    int n = 0;
    for (const FolderImportItem &item : items) {
        if (item.bookType == BookType::Novel)
            n += item.unitCount;
    }
    return n;
}

bool FolderImportAnalysis::allComics() const
{
    if (items.isEmpty())
        return false;
    for (const FolderImportItem &item : items) {
        if (item.bookType != BookType::Comic)
            return false;
    }
    return true;
}

bool FolderImportAnalysis::allEpisodeCapable() const
{
    if (items.isEmpty())
        return false;
    for (const FolderImportItem &item : items) {
        if (!item.episodeCapable)
            return false;
    }
    return true;
}

bool FolderImportAnalysis::canBundleEpisodes() const
{
    return items.size() >= 2 && allComics() && allEpisodeCapable();
}

bool FolderImportAnalysis::hasSubfolderGroups() const
{
    QSet<QString> names;
    for (const FolderImportItem &item : items) {
        if (!item.groupName.trimmed().isEmpty())
            names.insert(item.groupName.trimmed());
    }
    return !names.isEmpty();
}

bool FolderImportAnalysis::looksLikeEpisodeSeries() const
{
    if (items.size() < 2 || !allComics() || !allEpisodeCapable())
        return false;

    const QString firstPrefix = strippedEpisodePrefix(items.first().displayName);
    bool samePrefix = true;
    bool allEmpty = true;
    bool allMarker = true;
    for (const FolderImportItem &item : items) {
        const QString prefix = strippedEpisodePrefix(item.displayName);
        if (!prefix.isEmpty())
            allEmpty = false;
        if (prefix.compare(firstPrefix, Qt::CaseInsensitive) != 0)
            samePrefix = false;
        if (!hasEpisodeMarker(item.displayName))
            allMarker = false;
    }
    if (allMarker || allEmpty)
        return true;
    return samePrefix && !firstPrefix.isEmpty();
}

FolderImportAnalysis ImportFolderAnalyzer::analyze(const QString &folderPath, const QString &zipEncoding)
{
    FolderImportAnalysis analysis;
    const QString clean = cleanAbsolute(folderPath);
    analysis.rootPath = clean;
    const QFileInfo rootInfo(clean);
    analysis.rootName = rootInfo.fileName().trimmed().isEmpty()
            ? clean : rootInfo.fileName().trimmed();

    const QFileInfo info(clean);
    if (!info.exists() || !info.isDir())
        return analysis;

    // 传入根目录自身时，scanDirectory 要保证 rootPath 是分析根，groupName 相对根计算。
    // 根目录自身若只是纯图片文件夹，会在 scanDirectory 里按整包一个漫画返回。
    ScanResult scan = scanDirectory(clean, clean, zipEncoding);
    analysis.items = scan.items;
    analysis.skippedCount = scan.skippedCount;
    analysis.skippedNames = scan.skippedNames;
    // 根目录自身是图片文件夹时 displayName 为根目录名；嵌套子目录同理
    for (FolderImportItem &item : analysis.items)
        item.groupName = groupNameFor(clean, item.path);
    return analysis;
}
