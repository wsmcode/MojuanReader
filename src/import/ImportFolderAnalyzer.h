#pragma once

#include "../data/Models.h"

#include <QList>
#include <QString>
#include <QStringList>

/**
 * 「导入文件夹」自动分析结果：
 *  - 递归扫描文件夹，把真正能导入的最小单元找出来：
 *      漫画压缩包（CBZ / ZIP / CBR / RAR / 7Z）
 *      漫画图片文件夹（只含散图，含子目录）
 *      TXT 小说
 *  - 图片文件夹规则与 ImportService::importFolder 一致：有直接散图的目录按整包一个漫画处理，
 *    不会把子目录里的散图拆成多本；混放压缩包时只导入压缩包，忽略旁边的散图 / 封面。
 *  - 其余不支持或损坏的内容只计数并记入 skippedNames，不阻塞导入。
 */
struct FolderImportItem
{
    QString path;             // 绝对路径
    QString relPath;          // 相对所选文件夹的路径（'/' 分隔；根目录自身为 "."）
    QString displayName;      // 文件名（去扩展名）/ 文件夹名
    QString groupName;        // 顶层子文件夹名（用于按子文件夹分组；根目录项目为空）
    BookType bookType = BookType::Comic;
    FileKind kind = FileKind::Other;
    QString format;           // CBZ / ZIP / RAR / CBR / 7Z / 文件夹 / TXT
    int unitCount = 0;        // 页数或章节数；待解压压缩包为 0
    bool episodeCapable = false;   // 能否作为「分集」合并（文件夹 / ZIP / CBZ，且不是嵌套压缩包）
    QString note;             // 附加提示（含嵌套压缩包 / 导入时自动解压）
};

struct FolderImportAnalysis
{
    QString rootPath;
    QString rootName;
    QList<FolderImportItem> items;   // 按相对路径自然排序（分集顺序直接用它）
    QStringList skippedNames;
    int skippedCount = 0;

    bool empty() const { return items.isEmpty(); }
    int comicCount() const;
    int novelCount() const;
    int totalComicPages() const;
    int totalNovelChapters() const;
    bool allComics() const;
    bool allEpisodeCapable() const;
    bool canBundleEpisodes() const;
    bool hasSubfolderGroups() const;
    bool looksLikeEpisodeSeries() const;
};

class ImportFolderAnalyzer
{
public:
    /** 扫描 folderPath；zipEncoding 与导入设置一致（auto / utf-8 / gbk） */
    static FolderImportAnalysis analyze(const QString &folderPath,
                                        const QString &zipEncoding = QStringLiteral("auto"));
};
