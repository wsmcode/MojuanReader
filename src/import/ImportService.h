#pragma once

#include "../data/Models.h"

#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class Database;

/**
 * 导入结果（一本 / 一个文件一条）。
 *  - Imported：成功进库
 *  - Duplicate：MD5 命中已有文件，跳过
 *  - Unsupported：类型暂不支持（例如预留的 TXT / EPUB 小说）
 *  - Failed：解析 / 复制 / 写库失败（坏文件互不影响，批量继续）
 */
enum class ImportStatus { Imported, Duplicate, Unsupported, Failed };

inline QString importStatusText(ImportStatus status)
{
    switch (status) {
    case ImportStatus::Imported:    return QStringLiteral("已导入");
    case ImportStatus::Duplicate:   return QStringLiteral("重复跳过");
    case ImportStatus::Unsupported: return QStringLiteral("暂不支持");
    case ImportStatus::Failed:      return QStringLiteral("失败");
    }
    return QStringLiteral("未知");
}

struct ImportResult
{
    QString sourcePath;
    ImportStatus status = ImportStatus::Failed;
    QString message;             // 失败原因 / 重复说明 / 成功提示
    qint64 bookId = 0;           // Imported 或 Duplicate 时关联的条目 id
    QString title;
    int pageCount = 0;
    QString coverPath;
};

struct ImportSummary
{
    QList<ImportResult> results;

    int count(ImportStatus status) const
    {
        int n = 0;
        for (const ImportResult &r : results) {
            if (r.status == status)
                ++n;
        }
        return n;
    }
    int imported() const { return count(ImportStatus::Imported); }
    int duplicates() const { return count(ImportStatus::Duplicate); }
    int unsupported() const { return count(ImportStatus::Unsupported); }
    int failed() const { return count(ImportStatus::Failed); }
};

/** 文件丢失后的重新检测 / 更改存储位置结果 */
struct SourceRelinkResult
{
    bool ok = false;
    bool missing = false;      // 记录的位置上找不到文件
    bool mismatch = false;     // 候选文件与本书元数据对不上：已关联并标记（只提醒，不拦截阅读）
    int mismatchLevel = 0;     // 0 无；1 元数据不符（可忽略）；2 书名不符（不可忽略）
    bool changed = false;      // 文件指纹、页数 / 章节与旧记录不同
    bool relocated = false;    // 改到了新的存储位置
    QString path;              // 检查或新指定的路径
    QString message;           // 成功时的结果说明
    QString error;             // 失败原因
    QString candidateTitle;    // 候选文件解析出的标题
    QString mismatchDetail;    // 不符项说明（页数 / 章节数 / 书名 / 重复关联）
    int unitCount = 0;         // 漫画页数 / 小说章节数
};

struct EpisodeAddResult
{
    bool ok = false;
    qint64 fileId = 0;
    int pageCount = 0;
    QString title;
    QString message;   // 成功说明 / 失败原因
};

/** 导入选项（由调用方从 AppSettings 读取后传入，核心层不直接依赖 QSettings） */
struct ImportOptions
{
    QString fileTransferRule = QStringLiteral("copy");   // copy / move / link
    QString zipEncoding = QStringLiteral("auto");        // auto / utf-8 / gbk
    QString coverRule = QStringLiteral("first");         // first / index / manual
    int coverIndex = 1;                                  // coverRule == index 时取第几张（1 起）
    bool autoMetadata = true;                            // 按文件名自动补全标题 / 作者 / 出版年份
};

/**
 * 本地漫画导入链路（第 7 步）：
 *  文件夹（散图） / ZIP / CBZ
 *    -> 扫描图片并按自然顺序排序
 *    -> 计算 MD5（压缩包按整个文件；文件夹按“相对路径 + 每张图 MD5”的组合指纹）
 *    -> MD5 去重
 *    -> 提取第一页做封面（缩放后存 covers/<md5>.jpg）
 *    -> 按传输规则放到 files/（copy 复制 / move 移动 / link 仅引用原路径）
 *    -> 一个事务写 books + book_files + chapters（漫画写一条“全一话”，word_count 先存页数）
 *
 * 所有步骤都在当前线程同步执行；界面需要后台队列时用 ImportQueue 包一层。
 */
class ImportService
{
public:
    using ProgressCallback = std::function<void(int done, int total, const QString &currentPath)>;

    ImportService(Database &database, const QString &libraryRoot, const ImportOptions &options = ImportOptions());

    ImportSummary importPaths(const QStringList &paths, const ProgressCallback &progress = ProgressCallback()) const;
    ImportResult importOne(const QString &path) const;

    // ---- 第 14 步：原始文件丢失后的对接 ----
    // 路径存在、类型与文件记录匹配（文件夹 / ZIP·CBZ / TXT）
    static bool sourceExists(const BookFile &file);
    // 在原位置重新检测：存在则校验并按当前内容刷新 MD5 / 大小 / 页数或章节（保持书名、封面、元数据、进度）
    SourceRelinkResult refreshBookSource(qint64 bookId, qint64 fileId = 0) const;
    // 文件移动到新位置：校验 newPath 后把文件记录改指向它，并刷新页数 / 章节 / 进度
    SourceRelinkResult relocateBookSource(qint64 bookId, qint64 fileId, const QString &newPath) const;
    // 用户忽略「元数据不符」标记（仅限 level 1；书名不符 level 2 不可忽略）
    SourceRelinkResult ignoreMismatchedSource(qint64 bookId) const;

    // ---- 第 15 步：分集 ----
    // 把本地漫画文件夹 / ZIP / CBZ 作为新的一集追加到当前漫画（复制进书库 files/，按导入顺序排在最后）
    EpisodeAddResult addEpisodeToBook(qint64 bookId, const QString &path) const;
    // 导入文件夹时的「分集导入」：按 paths 顺序创建一个多集合集（第一项建书并改合集名，其余依次追加为分集）
    // summary.results[0] 是合集主结果（Imported/Duplicate/Failed），后续失败项也会追加为 Failed 结果
    ImportSummary importEpisodeBundle(const QString &bookTitle, const QStringList &paths,
                                      const ProgressCallback &progress = ProgressCallback()) const;
    // 把某一集从当前漫画中移出为独立的漫画（保留文件、标题与自动封面，不丢内容）
    bool detachEpisode(qint64 bookId, qint64 fileId, qint64 *newBookIdOut = nullptr,
                       QString *message = nullptr, QString *error = nullptr) const;
    // 修改某一集的显示名（阅读窗口底部与简介页分集列表都会更新）
    bool renameEpisode(qint64 bookId, qint64 fileId, const QString &title, QString *error = nullptr) const;
    // 调整分集顺序：delta = -1 上移一集，+1 下移一集
    bool moveEpisode(qint64 bookId, qint64 fileId, int delta, QString *error = nullptr) const;
    // 按给定文件 id 顺序重排分集（无序分集切换时按文件名自然排序用）
    bool reorderEpisodes(qint64 bookId, const QList<qint64> &orderedFileIds, QString *error = nullptr) const;

private:
    ImportResult importOneCore(const QString &path) const;
    SourceRelinkResult applyRelink(qint64 bookId, const Book &book, BookFile file,
                                   const QString &path, bool locationChanged) const;
    void recordQuarantine(const QString &sourcePath, const QString &reason) const;
    ImportResult importFolder(const QString &dirPath) const;
    ImportResult importArchive(const QString &archivePath, const QString &extension) const;
    // RAR / CBR / 7Z 以及含嵌套压缩包的 ZIP：先解压到临时目录、展开嵌套压缩包，再走文件夹导入链路
    ImportResult importStagedArchive(const QString &archivePath, const QString &extension) const;
    ImportResult importTxt(const QString &txtPath) const;   // 第 11 步顺手接入的最小 TXT 小说导入
    std::optional<ImportResult> duplicateResult(const QString &sourcePath, const QString &md5) const;

    bool insertComic(const QString &title, const QString &coverPath, const QString &storedPath,
                     FileKind kind, qint64 fileSize, qint64 modifiedAt, const QString &md5,
                     int pageCount, const QString &author, const QString &publishedOn,
                     qint64 *bookIdOut, QString *error) const;

    bool insertNovel(const QString &title, const QString &storedPath, qint64 fileSize, qint64 modifiedAt,
                     const QString &md5, const QStringList &chapterTitles, const QList<int> &chapterCharCounts,
                     const QString &author, const QString &publishedOn,
                     qint64 *bookIdOut, QString *error) const;

    Database &m_db;
    QString m_root;
    ImportOptions m_options;
};

Q_DECLARE_METATYPE(ImportResult)
Q_DECLARE_METATYPE(ImportSummary)
