#include "ImportService.h"

#include "ArchiveExtract.h"
#include "MetadataTools.h"
#include "ZipArchive.h"

#include "../app/LibraryPaths.h"
#include "../data/BookDao.h"
#include "../data/ChapterDao.h"
#include "../data/Database.h"
#include "../data/FileDao.h"
#include "../reading/NovelDocument.h"

#include <QBuffer>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QSqlDatabase>
#include <QSqlError>
#include <QTemporaryDir>
#include <QTextStream>

#include <algorithm>

namespace {

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

ImportResult failedResult(const QString &sourcePath, const QString &message)
{
    ImportResult r;
    r.sourcePath = sourcePath;
    r.status = ImportStatus::Failed;
    r.message = message;
    return r;
}

struct ImportMeta
{
    QString title;
    QString author;
    QString publishedOn;
};

// 从文件 / 文件夹名解析标题、作者、出版年份；关闭自动补全时原样当标题（空名回退“未命名”）
ImportMeta resolveImportMeta(const QString &rawStem, const ImportOptions &options)
{
    ImportMeta meta;
    const QString raw = rawStem.trimmed();
    meta.title = raw.isEmpty() ? QStringLiteral("未命名") : raw;
    if (!options.autoMetadata || raw.isEmpty())
        return meta;
    const MetadataTools::FilenameInfo parsed = MetadataTools::parseFilenameStem(raw);
    if (!parsed.title.trimmed().isEmpty())
        meta.title = parsed.title.trimmed();
    meta.author = parsed.author.trimmed();
    meta.publishedOn = parsed.publishedOn.trimmed();
    return meta;
}

QString normalizedTransferRule(const QString &rule)
{
    const QString r = rule.trimmed().toLower();
    if (r == QLatin1String("move") || r == QLatin1String("link"))
        return r;
    return QStringLiteral("copy");
}

/** -1 = 不自动取封面（manual）；否则返回 0 起的页码（first / index；越界夹到最后一页） */
int coverPageIndex(int pageCount, const ImportOptions &options)
{
    if (options.coverRule == QLatin1String("manual"))
        return -1;
    if (options.coverRule == QLatin1String("index") && pageCount > 0)
        return qBound(1, options.coverIndex, pageCount) - 1;
    return pageCount > 0 ? 0 : -1;
}

/** 读取整个文件到内存（用于封面提取，带大小上限，避免异常大文件吃内存） */
bool readFileBytes(const QString &path, QByteArray *out, QString *error, qint64 maxBytes = 128LL * 1024 * 1024)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法打开文件：%1").arg(file.errorString()));
        return false;
    }
    if (file.size() > maxBytes) {
        setErr(error, QStringLiteral("文件过大（超过 128MB），拒绝读取"));
        return false;
    }
    *out = file.readAll();
    if (out->isEmpty()) {
        setErr(error, QStringLiteral("文件为空"));
        return false;
    }
    return true;
}

/** 计算一个文件的 MD5（流式读取，不把大压缩包整个读进内存） */
bool md5OfFile(const QString &path, QString *md5Out, qint64 *sizeOut, qint64 *modifiedOut, QString *error)
{
    QFile file(path);
    QFileInfo info(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法读取文件：%1").arg(file.errorString()));
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Md5);
    if (!hash.addData(&file)) {
        setErr(error, QStringLiteral("读取文件计算 MD5 失败"));
        return false;
    }
    *md5Out = QString::fromLatin1(hash.result().toHex());
    if (sizeOut)
        *sizeOut = info.size();
    if (modifiedOut)
        *modifiedOut = info.lastModified().toSecsSinceEpoch();
    return true;
}

/** 文件夹指纹：把“每张图的相对路径 + 各自 MD5”按页序拼起来再做 MD5，结果与文件夹所在盘符无关 */
bool fingerprintFolder(const QString &dirPath, const QStringList &relPages,
                       QString *md5Out, qint64 *totalSizeOut, QString *error)
{
    QCryptographicHash hash(QCryptographicHash::Md5);
    qint64 totalSize = 0;
    for (const QString &rel : relPages) {
        QString fileMd5;
        qint64 fileSize = 0;
        const QString abs = QDir(dirPath).filePath(rel);
        if (!md5OfFile(abs, &fileMd5, &fileSize, nullptr, error))
            return false;
        totalSize += fileSize;
        const QByteArray normalizedRel = rel.toUtf8();
        hash.addData(QByteArrayView(normalizedRel));
        hash.addData(QByteArrayView("\0", 1));
        hash.addData(QByteArrayView(fileMd5.toLatin1()));
        hash.addData(QByteArrayView("\n", 1));
    }
    *md5Out = QString::fromLatin1(hash.result().toHex());
    if (totalSizeOut)
        *totalSizeOut = totalSize;
    return true;
}

QImage decodeImage(const QByteArray &bytes)
{
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    return reader.read();
}

/** 保存封面：长边过宽时缩到 640 宽，统一转 JPEG，存到 covers/<md5>.jpg */
bool saveCover(const QByteArray &imageBytes, const QString &destPath, QString *error)
{
    QImage image = decodeImage(imageBytes);
    if (image.isNull()) {
        setErr(error, QStringLiteral("第一页图片无法解码"));
        return false;
    }
    constexpr int kCoverWidth = 640;
    if (image.width() > kCoverWidth)
        image = image.scaledToWidth(kCoverWidth, Qt::SmoothTransformation);

    // 带透明通道的 PNG 铺到纸白底上再存 JPEG，避免透明区域变黑
    if (image.hasAlphaChannel()) {
        QImage background(image.size(), QImage::Format_RGB32);
        background.fill(QColor(251, 250, 246));
        QPainter painter(&background);
        painter.drawImage(0, 0, image);
        painter.end();
        image = background;
    }
    if (!QDir().mkpath(QFileInfo(destPath).absolutePath())) {
        setErr(error, QStringLiteral("无法创建封面目录"));
        return false;
    }
    if (!image.save(destPath, "JPG", 86)) {
        setErr(error, QStringLiteral("保存封面失败"));
        return false;
    }
    return true;
}

bool copyFolderPages(const QString &srcDir, const QString &dstDir, const QStringList &relPages, QString *error)
{
    if (!QDir().mkpath(dstDir)) {
        setErr(error, QStringLiteral("无法创建目录：%1").arg(dstDir));
        return false;
    }
    for (const QString &rel : relPages) {
        const QString src = QDir(srcDir).filePath(rel);
        const QString dst = QDir(dstDir).filePath(rel);
        if (!QDir().mkpath(QFileInfo(dst).absolutePath())) {
            setErr(error, QStringLiteral("无法创建目录：%1").arg(QFileInfo(dst).absolutePath()));
            QDir(dstDir).removeRecursively();
            return false;
        }
        if (!QFile::copy(src, dst)) {
            setErr(error, QStringLiteral("复制图片失败：%1").arg(rel));
            QDir(dstDir).removeRecursively();
            return false;
        }
    }
    return true;
}

bool moveFolderPages(const QString &srcDir, const QString &dstDir, const QStringList &relPages, QString *error)
{
    if (!QDir().mkpath(QFileInfo(dstDir).absolutePath())) {
        setErr(error, QStringLiteral("无法创建目录：%1").arg(QFileInfo(dstDir).absolutePath()));
        return false;
    }
    if (QDir().rename(srcDir, dstDir))
        return true;   // 同一盘符直接改名，快且原子

    // 跨盘符退化：先完整复制，成功后再删原目录
    if (!copyFolderPages(srcDir, dstDir, relPages, error))
        return false;
    if (!QDir(srcDir).removeRecursively()) {
        QDir(dstDir).removeRecursively();
        setErr(error, QStringLiteral("已复制但无法删除原目录"));
        return false;
    }
    return true;
}

bool copyArchiveFile(const QString &src, const QString &dst, QString *error)
{
    if (!QDir().mkpath(QFileInfo(dst).absolutePath())) {
        setErr(error, QStringLiteral("无法创建目录：%1").arg(QFileInfo(dst).absolutePath()));
        return false;
    }
    if (QFile::exists(dst) && !QFile::remove(dst)) {
        setErr(error, QStringLiteral("无法清理旧文件：%1").arg(dst));
        return false;
    }
    if (!QFile::copy(src, dst)) {
        setErr(error, QStringLiteral("复制压缩包失败"));
        return false;
    }
    return true;
}

bool moveArchiveFile(const QString &src, const QString &dst, QString *error)
{
    if (!QDir().mkpath(QFileInfo(dst).absolutePath())) {
        setErr(error, QStringLiteral("无法创建目录：%1").arg(QFileInfo(dst).absolutePath()));
        return false;
    }
    if (QFile::exists(dst) && !QFile::remove(dst)) {
        setErr(error, QStringLiteral("无法清理旧文件：%1").arg(dst));
        return false;
    }
    if (QFile::rename(src, dst))
        return true;
    // 跨盘符退化：复制 + 删源
    if (!QFile::copy(src, dst)) {
        setErr(error, QStringLiteral("移动压缩包失败（复制阶段）"));
        return false;
    }
    if (!QFile::remove(src)) {
        QFile::remove(dst);
        setErr(error, QStringLiteral("移动压缩包失败（无法删除原文件）"));
        return false;
    }
    return true;
}

/**
 * 展开临时目录里的嵌套压缩包：把内层 zip / cbz / rar / cbr / 7z 解到旁边单独的目录并删掉内层压缩包文件，
 * 这样后面 importFolder 递归扫图时会把外层和内层的图片一起按自然顺序收进来。
 * 限制深度 3 层、最多 32 个，避免压缩炸弹式的递归。
 */
void expandNestedArchives(const QString &dirPath, const QString &zipEncoding, int depth,
                          int *extractedCount, int *failedCount, QStringList *notes)
{
    constexpr int kMaxDepth = 3;
    constexpr int kMaxNested = 32;
    if (depth >= kMaxDepth)
        return;

    QList<QString> archives;
    QDirIterator it(dirPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString abs = it.next();
        if (ArchiveExtract::isArchivePath(abs))
            archives.append(abs);
    }

    for (const QString &abs : archives) {
        if (*extractedCount >= kMaxNested)
            break;
        const QFileInfo ai(abs);
        QString target = ai.absolutePath() + QLatin1Char('/') + ai.fileName() + QStringLiteral("_extracted");
        int suffix = 1;
        while (QFileInfo::exists(target)) {
            target = ai.absolutePath() + QLatin1Char('/') + ai.fileName()
                    + QStringLiteral("_extracted_%1").arg(suffix++);
        }
        QString err;
        if (!ArchiveExtract::extractTo(abs, target, zipEncoding, &err)) {
            ++(*failedCount);
            if (notes)
                notes->append(QStringLiteral("嵌套压缩包 %1 解压失败：%2").arg(ai.fileName(), err));
            continue;
        }
        QFile::remove(abs);
        ++(*extractedCount);
        expandNestedArchives(target, zipEncoding, depth + 1, extractedCount, failedCount, notes);
    }
}

QStringList collectImageRelPaths(const QString &dirPath)
{
    QStringList relPages;
    QDirIterator it(dirPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    const QDir baseDir(dirPath);
    while (it.hasNext()) {
        const QString abs = it.next();
        const QString rel = baseDir.relativeFilePath(abs);
        if (ZipArchive::isIgnoredPath(rel) || !ZipArchive::isImageName(rel))
            continue;
        relPages.append(QDir::fromNativeSeparators(rel));
    }
    std::sort(relPages.begin(), relPages.end(), [](const QString &a, const QString &b) {
        return ZipArchive::naturalLess(a, b);
    });
    return relPages;
}

} // namespace

ImportService::ImportService(Database &database, const QString &libraryRoot, const ImportOptions &options)
    : m_db(database)
    , m_root(QDir::cleanPath(libraryRoot.trimmed()))
    , m_options(options)
{
    if (m_root.isEmpty())
        m_root = LibraryPaths::defaultRoot();
    m_options.fileTransferRule = normalizedTransferRule(m_options.fileTransferRule);
    m_options.zipEncoding = m_options.zipEncoding.trimmed().isEmpty()
            ? QStringLiteral("auto") : m_options.zipEncoding.trimmed();
    if (m_options.coverRule != QLatin1String("index") && m_options.coverRule != QLatin1String("manual"))
        m_options.coverRule = QStringLiteral("first");
    m_options.coverIndex = qBound(1, m_options.coverIndex, 999);
}

ImportSummary ImportService::importPaths(const QStringList &paths, const ProgressCallback &progress) const
{
    ImportSummary summary;
    const int total = paths.size();
    for (int i = 0; i < total; ++i) {
        const ImportResult r = importOne(paths.at(i));
        summary.results.append(r);
        if (progress)
            progress(i + 1, total, paths.at(i));
    }
    return summary;
}

ImportResult ImportService::importOne(const QString &path) const
{
    ImportResult r = importOneCore(path);
    if (r.status == ImportStatus::Failed)
        recordQuarantine(r.sourcePath.isEmpty() ? path : r.sourcePath, r.message);
    return r;
}

void ImportService::recordQuarantine(const QString &sourcePath, const QString &reason) const
{
    const QString qdir = m_root + QStringLiteral("/quarantine");
    if (!QDir().mkpath(qdir))
        return;
    QFile log(qdir + QStringLiteral("/import_failures.log"));
    if (!log.open(QIODevice::Append | QIODevice::Text))
        return;
    QTextStream ts(&log);
    ts.setEncoding(QStringConverter::Utf8);
    QString cleanReason = reason;
    cleanReason.replace(QLatin1Char('\t'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
    ts << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
       << QLatin1Char('\t') << QDir::cleanPath(sourcePath)
       << QLatin1Char('\t') << cleanReason << '\n';
}

ImportResult ImportService::importOneCore(const QString &path) const
{
    const QFileInfo info(path);
    if (!info.exists()) {
        const QString source = QDir::cleanPath(info.absoluteFilePath());
        return failedResult(source, QStringLiteral("路径不存在"));
    }

    const QString source = QDir::cleanPath(info.absoluteFilePath());
    if (info.isDir())
        return importFolder(source);

    const QString ext = info.suffix().toLower();
    if (ext == QLatin1String("zip") || ext == QLatin1String("cbz"))
        return importArchive(source, ext);

    if (ArchiveExtract::needsExternalTool(ext))
        return importStagedArchive(source, ext);

    if (ext == QLatin1String("txt"))
        return importTxt(source);
    ImportResult r;
    r.sourcePath = source;
    r.title = info.completeBaseName();
    if (ext == QLatin1String("epub")) {
        // 小说 EPUB 仍留待后续步骤接入解析
        r.status = ImportStatus::Unsupported;
        r.message = QStringLiteral("暂不支持 EPUB，目前小说只支持 TXT");
    } else {
        r.status = ImportStatus::Unsupported;
        r.message = QStringLiteral("不支持的文件类型：%1（支持文件夹、ZIP / CBZ / RAR / CBR / 7Z、TXT）")
                .arg(ext.isEmpty() ? QStringLiteral("无扩展名") : ext);
    }
    return r;
}

std::optional<ImportResult> ImportService::duplicateResult(const QString &sourcePath, const QString &md5) const
{
    if (md5.trimmed().isEmpty())
        return std::nullopt;
    const QList<BookFile> files = FileDao(m_db).findByMd5(md5);
    if (files.isEmpty())
        return std::nullopt;

    const BookFile &existing = files.first();
    ImportResult r;
    r.sourcePath = sourcePath;
    r.status = ImportStatus::Duplicate;
    r.bookId = existing.bookId;
    r.message = QStringLiteral("书库中已有相同文件（条目 #%1），已跳过").arg(existing.bookId);
    if (const std::optional<Book> book = BookDao(m_db).findById(existing.bookId)) {
        r.title = book->title;
        r.coverPath = book->coverPath;
    }
    const QList<Chapter> chapters = ChapterDao(m_db).listByBook(existing.bookId);
    if (!chapters.isEmpty())
        r.pageCount = chapters.first().wordCount;
    return r;
}

bool ImportService::insertComic(const QString &title, const QString &coverPath, const QString &storedPath,
                                FileKind kind, qint64 fileSize, qint64 modifiedAt, const QString &md5,
                                int pageCount, const QString &author, const QString &publishedOn,
                                qint64 *bookIdOut, QString *error) const
{
    QSqlDatabase sqlDb = m_db.db();
    if (!sqlDb.transaction()) {
        setErr(error, QStringLiteral("开启事务失败：%1").arg(sqlDb.lastError().text()));
        return false;
    }

    BookDao bookDao(m_db);
    FileDao fileDao(m_db);
    ChapterDao chapterDao(m_db);

    Book book;
    book.type = BookType::Comic;
    book.title = title;
    book.author = author;
    book.publishedOn = publishedOn;
    book.coverPath = coverPath;
    book.sourceKey = QStringLiteral("local");
    const qint64 bookId = bookDao.insert(book, error);
    if (bookId <= 0) {
        sqlDb.rollback();
        return false;
    }

    BookFile file;
    file.bookId = bookId;
    file.path = storedPath;
    file.kind = kind;
    file.fileSize = fileSize;
    file.modifiedAt = modifiedAt;
    file.md5 = md5;
    file.sortOrder = 0;
    file.status = FileStatus::Ok;
    const qint64 fileId = fileDao.add(file, error);
    if (fileId <= 0) {
        sqlDb.rollback();
        return false;
    }

    // 漫画先写入一条“全一话”章节：word_count 暂存页数，阅读页后面直接按章节拿页数
    Chapter chapter;
    chapter.bookId = bookId;
    chapter.fileId = fileId;
    chapter.indexNo = 1;
    chapter.title = QStringLiteral("全一话");
    chapter.wordCount = pageCount;
    if (chapterDao.add(chapter, error) <= 0) {
        sqlDb.rollback();
        return false;
    }

    if (!sqlDb.commit()) {
        setErr(error, QStringLiteral("提交事务失败：%1").arg(sqlDb.lastError().text()));
        sqlDb.rollback();
        return false;
    }
    if (bookIdOut)
        *bookIdOut = bookId;
    return true;
}

ImportResult ImportService::importFolder(const QString &dirPath) const
{
    const QFileInfo dirInfo(dirPath);
    const QString rawTitle = dirInfo.fileName().trimmed();
    const ImportMeta meta = resolveImportMeta(rawTitle, m_options);
    const QString title = meta.title;

    if (!QDir().mkpath(LibraryPaths::filesDir(m_root)) || !QDir().mkpath(LibraryPaths::coversDir(m_root)))
        return failedResult(dirPath, QStringLiteral("无法创建书库目录（files / covers）"));

    // 1) 扫描图片（递归子目录，过滤隐藏文件 / __MACOSX 等垃圾），按自然顺序排页
    QStringList relPages;
    QDirIterator it(dirPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    const QDir baseDir(dirPath);
    while (it.hasNext()) {
        const QString abs = it.next();
        const QString rel = baseDir.relativeFilePath(abs);
        if (ZipArchive::isIgnoredPath(rel) || !ZipArchive::isImageName(rel))
            continue;
        relPages.append(QDir::fromNativeSeparators(rel));
    }
    std::sort(relPages.begin(), relPages.end(), [](const QString &a, const QString &b) {
        return ZipArchive::naturalLess(a, b);
    });
    if (relPages.isEmpty())
        return failedResult(dirPath, QStringLiteral("文件夹里没有支持的图片（jpg / png / webp / bmp / gif）"));

    // 2) 文件夹指纹 MD5 + 去重
    QString md5;
    qint64 totalSize = 0;
    QString error;
    if (!fingerprintFolder(dirPath, relPages, &md5, &totalSize, &error))
        return failedResult(dirPath, error);
    if (const std::optional<ImportResult> dup = duplicateResult(dirPath, md5))
        return *dup;

    // 3) 按封面提取规则取页做封面（manual 不自动生成；index 超出页数时夹到最后一页）
    const int coverIdx = coverPageIndex(relPages.size(), m_options);
    QString coverPath;
    if (coverIdx >= 0) {
        const QString coverImage = baseDir.filePath(relPages.at(coverIdx));
        QByteArray coverBytes;
        if (!readFileBytes(coverImage, &coverBytes, &error))
            return failedResult(dirPath, QStringLiteral("读取封面页失败：%1").arg(error));
        coverPath = LibraryPaths::coversDir(m_root) + QLatin1Char('/') + md5 + QStringLiteral(".jpg");
        if (!saveCover(coverBytes, coverPath, &error))
            return failedResult(dirPath, error);
    }

    // 4) 按传输规则放文件
    const QString rule = m_options.fileTransferRule;
    QString storedPath;
    bool placedFolder = false;
    bool moved = false;
    if (rule == QLatin1String("link")) {
        storedPath = dirPath;
    } else {
        const QString destDir = LibraryPaths::filesDir(m_root) + QLatin1Char('/') + md5
                + QLatin1Char('/') + (rawTitle.isEmpty() ? title : rawTitle);
        if (rule == QLatin1String("move")) {
            if (!moveFolderPages(dirPath, destDir, relPages, &error)) {
                if (!coverPath.isEmpty()) QFile::remove(coverPath);
                return failedResult(dirPath, error);
            }
            moved = true;
        } else {
            if (!copyFolderPages(dirPath, destDir, relPages, &error)) {
                if (!coverPath.isEmpty()) QFile::remove(coverPath);
                return failedResult(dirPath, error);
            }
        }
        placedFolder = true;
        storedPath = destDir;
    }

    // 5) 单事务写库；失败则回滚并撤销刚放好的文件和封面
    qint64 bookId = 0;
    if (!insertComic(title, coverPath, storedPath, FileKind::Folder, totalSize,
                     dirInfo.lastModified().toSecsSinceEpoch(), md5, int(relPages.size()),
                     meta.author, meta.publishedOn, &bookId, &error)) {
        if (placedFolder) {
            if (moved) {
                if (!QDir().rename(storedPath, dirPath))
                    QDir(storedPath).removeRecursively();
            } else {
                QDir(storedPath).removeRecursively();
            }
        }
        if (!coverPath.isEmpty()) QFile::remove(coverPath);
        return failedResult(dirPath, QStringLiteral("写入书库失败：%1").arg(error));
    }

    ImportResult r;
    r.sourcePath = dirPath;
    r.status = ImportStatus::Imported;
    r.bookId = bookId;
    r.title = title;
    r.pageCount = int(relPages.size());
    r.coverPath = coverPath;
    r.message = QStringLiteral("导入成功（%1 页）").arg(r.pageCount);
    return r;
}

ImportResult ImportService::importArchive(const QString &archivePath, const QString &extension) const
{
    const QFileInfo info(archivePath);
    const ImportMeta meta = resolveImportMeta(info.completeBaseName(), m_options);
    const QString title = meta.title;
    const FileKind kind = extension == QLatin1String("cbz") ? FileKind::Cbz : FileKind::Zip;

    if (!QDir().mkpath(LibraryPaths::filesDir(m_root)) || !QDir().mkpath(LibraryPaths::coversDir(m_root)))
        return failedResult(archivePath, QStringLiteral("无法创建书库目录（files / covers）"));

    // 1) 压缩包本身算 MD5，先查重（重复时连压缩包都不用解析）
    QString md5;
    qint64 fileSize = 0;
    qint64 modifiedAt = 0;
    QString error;
    if (!md5OfFile(archivePath, &md5, &fileSize, &modifiedAt, &error))
        return failedResult(archivePath, error);
    if (const std::optional<ImportResult> dup = duplicateResult(archivePath, md5))
        return *dup;

    // 2) 解析 ZIP 中央目录，列出图片页
    ZipArchive zip;
    if (!zip.open(archivePath, m_options.zipEncoding, &error))
        return failedResult(archivePath, QStringLiteral("无法解析压缩包：%1").arg(error));
    const QList<ZipArchive::Entry> pages = zip.imageEntries();
    const bool hasNested = zip.hasNestedArchive();
    if (pages.isEmpty() && !hasNested)
        return failedResult(archivePath, QStringLiteral("压缩包里没有支持的图片（jpg / png / webp / bmp / gif）"));
    if (hasNested) {
        // 含嵌套压缩包：不能只读外层 ZIP 的图片，改走“整体解压到临时目录 + 展开内层再按文件夹导入”
        return importStagedArchive(archivePath, extension);
    }

    // 3) 按封面提取规则读封面页并验证能解码（manual 不自动取封面；index 超出时夹到最后一页）
    const int coverIdx = coverPageIndex(pages.size(), m_options);
    QString coverPath;
    if (coverIdx >= 0) {
        const QByteArray coverBytes = zip.read(pages.at(coverIdx), 256LL * 1024 * 1024, &error);
        if (coverBytes.isEmpty())
            return failedResult(archivePath, QStringLiteral("读取封面页失败：%1").arg(error.isEmpty() ? QStringLiteral("压缩包可能损坏") : error));
        coverPath = LibraryPaths::coversDir(m_root) + QLatin1Char('/') + md5 + QStringLiteral(".jpg");
        if (!saveCover(coverBytes, coverPath, &error))
            return failedResult(archivePath, QStringLiteral("解析封面页失败（压缩包可能损坏）：%1").arg(error));
    }

    // 4) 按传输规则放压缩包文件
    const QString rule = m_options.fileTransferRule;
    QString storedPath;
    bool placedArchive = false;
    bool moved = false;
    if (rule == QLatin1String("link")) {
        storedPath = archivePath;
    } else {
        const QString destPath = LibraryPaths::filesDir(m_root) + QLatin1Char('/') + md5
                + QLatin1Char('/') + info.fileName();
        if (rule == QLatin1String("move")) {
            if (!moveArchiveFile(archivePath, destPath, &error)) {
                if (!coverPath.isEmpty()) QFile::remove(coverPath);
                return failedResult(archivePath, error);
            }
            moved = true;
        } else {
            if (!copyArchiveFile(archivePath, destPath, &error)) {
                if (!coverPath.isEmpty()) QFile::remove(coverPath);
                return failedResult(archivePath, error);
            }
        }
        placedArchive = true;
        storedPath = destPath;
    }

    // 5) 单事务写库；失败回滚 + 清理
    qint64 bookId = 0;
    if (!insertComic(title, coverPath, storedPath, kind, fileSize, modifiedAt, md5,
                     int(pages.size()), meta.author, meta.publishedOn, &bookId, &error)) {
        if (placedArchive) {
            if (moved) {
                if (!QFile::rename(storedPath, archivePath))
                    QFile::remove(storedPath);
            } else {
                QFile::remove(storedPath);
            }
            QDir().rmdir(QFileInfo(storedPath).absolutePath());   // 只删空的 files/<md5> 目录
        }
        if (!coverPath.isEmpty()) QFile::remove(coverPath);
        return failedResult(archivePath, QStringLiteral("写入书库失败：%1").arg(error));
    }

    ImportResult r;
    r.sourcePath = archivePath;
    r.status = ImportStatus::Imported;
    r.bookId = bookId;
    r.title = title;
    r.pageCount = int(pages.size());
    r.coverPath = coverPath;
    r.message = QStringLiteral("导入成功（%1 页）").arg(r.pageCount);
    return r;
}

// =====================================================================
// RAR / CBR / 7Z（以及含嵌套压缩包的 ZIP）：临时解压 -> 展开嵌套 -> 走文件夹导入
// =====================================================================

ImportResult ImportService::importStagedArchive(const QString &archivePath, const QString &extension) const
{
    const QFileInfo info(archivePath);
    QString title = info.completeBaseName().trimmed();
    if (title.isEmpty())
        title = QStringLiteral("未命名");

    if (!QDir().mkpath(LibraryPaths::filesDir(m_root)) || !QDir().mkpath(LibraryPaths::coversDir(m_root)))
        return failedResult(archivePath, QStringLiteral("无法创建书库目录（files / covers）"));

    QTemporaryDir tmp(QDir::tempPath() + QStringLiteral("/mojuan_stage_XXXXXX"));
    if (!tmp.isValid())
        return failedResult(archivePath, QStringLiteral("无法创建临时解压目录"));

    // 临时目录直接用压缩包名做子目录名，文件夹导入链路算出来的标题就正好是压缩包名
    QString safeTitle = title;
    for (QChar &ch : safeTitle) {
        if (QStringLiteral("<>:\"/\\|?*").contains(ch))
            ch = QLatin1Char('_');
    }
    if (safeTitle.isEmpty() || safeTitle == QLatin1String(".") || safeTitle == QLatin1String(".."))
        safeTitle = QStringLiteral("archive");
    const QString contentDir = tmp.filePath(safeTitle);

    QString error;
    if (!ArchiveExtract::extractTo(archivePath, contentDir, m_options.zipEncoding, &error))
        return failedResult(archivePath, QStringLiteral("无法解压压缩包：%1").arg(error));

    int nestedOk = 0;
    int nestedFailed = 0;
    QStringList notes;
    expandNestedArchives(contentDir, m_options.zipEncoding, 0, &nestedOk, &nestedFailed, &notes);

    if (collectImageRelPaths(contentDir).isEmpty()) {
        QString msg = QStringLiteral("压缩包里没有支持的图片（jpg / png / webp / bmp / gif）");
        if (!notes.isEmpty())
            msg += QStringLiteral("；") + notes.join(QStringLiteral("；"));
        return failedResult(archivePath, msg);
    }

    // 临时解压目录不能写进书库：这里强制 copy 规则；原始压缩包再按用户设置的传输规则处理
    ImportOptions opts = m_options;
    opts.fileTransferRule = QStringLiteral("copy");
    ImportService folderImporter(m_db, m_root, opts);
    ImportResult r = folderImporter.importFolder(contentDir);
    r.sourcePath = archivePath;
    if (r.status == ImportStatus::Imported) {
        // 文件夹导入链路已按文件名解析并写入元数据；这里只把结果标题对齐成解析后的标题
        r.title = resolveImportMeta(title, m_options).title;
        if (nestedOk > 0) {
            r.message = QStringLiteral("导入成功（%1 页，含嵌套压缩包 %2 个）")
                    .arg(r.pageCount).arg(nestedOk);
        }
        if (m_options.fileTransferRule == QLatin1String("move")) {
            if (!QFile::remove(archivePath)) {
                QDir(archivePath).removeRecursively();
                if (QFileInfo::exists(archivePath))
                    r.message += QStringLiteral("；但原压缩包未能删除");
            }
        }
    } else if (r.status == ImportStatus::Failed && !notes.isEmpty()) {
        r.message += QStringLiteral("；") + notes.join(QStringLiteral("；"));
    }
    return r;
}

// =====================================================================
// TXT 小说导入（第 11 步顺带接入的最小版本）
// =====================================================================

ImportResult ImportService::importTxt(const QString &txtPath) const
{
    const QFileInfo info(txtPath);
    const ImportMeta meta = resolveImportMeta(info.completeBaseName(), m_options);
    const QString title = meta.title;

    if (!QDir().mkpath(LibraryPaths::filesDir(m_root)) || !QDir().mkpath(LibraryPaths::coversDir(m_root)))
        return failedResult(txtPath, QStringLiteral("无法创建书库目录（files / covers）"));

    // 1) MD5 去重
    QString md5, error;
    qint64 fileSize = 0, modifiedAt = 0;
    if (!md5OfFile(txtPath, &md5, &fileSize, &modifiedAt, &error))
        return failedResult(txtPath, error);
    if (const std::optional<ImportResult> dup = duplicateResult(txtPath, md5))
        return *dup;

    // 2) 读全文，按和阅读窗口完全相同的规则切章（NovelDocument::splitChapters）
    const QString text = NovelDocument::readTextFile(txtPath, &error);
    if (text.isEmpty())
        return failedResult(txtPath, error.isEmpty() ? QStringLiteral("文本为空") : error);
    QStringList titles;
    QStringList bodies;
    NovelDocument::splitChapters(text, &titles, &bodies);
    if (titles.isEmpty())
        return failedResult(txtPath, QStringLiteral("没有可导入的文本内容"));

    QList<int> charCounts;
    charCounts.reserve(bodies.size());
    for (const QString &body : bodies) {
        int n = 0;
        for (const QChar ch : body) {
            if (!ch.isSpace())
                ++n;
        }
        charCounts.append(n);
    }

    // 3) 按传输规则放文件
    const QString rule = m_options.fileTransferRule;
    QString storedPath;
    bool placedFile = false;
    bool moved = false;
    if (rule == QLatin1String("link")) {
        storedPath = txtPath;
    } else {
        const QString destPath = LibraryPaths::filesDir(m_root) + QLatin1Char('/') + md5
                + QLatin1Char('/') + info.fileName();
        if (rule == QLatin1String("move")) {
            if (!moveArchiveFile(txtPath, destPath, &error))
                return failedResult(txtPath, error);
            moved = true;
        } else {
            if (!copyArchiveFile(txtPath, destPath, &error))
                return failedResult(txtPath, error);
        }
        placedFile = true;
        storedPath = destPath;
    }

    // 4) 单事务写 books(type=novel) + book_files(kind=txt) + chapters(每章一条) + books.chapter_count
    qint64 bookId = 0;
    if (!insertNovel(title, storedPath, fileSize, modifiedAt, md5, titles, charCounts,
                     meta.author, meta.publishedOn, &bookId, &error)) {
        if (placedFile) {
            if (moved) {
                if (!QFile::rename(storedPath, txtPath))
                    QFile::remove(storedPath);
            } else {
                QFile::remove(storedPath);
            }
            QDir().rmdir(QFileInfo(storedPath).absolutePath());
        }
        return failedResult(txtPath, QStringLiteral("写入书库失败：%1").arg(error));
    }

    ImportResult r;
    r.sourcePath = txtPath;
    r.status = ImportStatus::Imported;
    r.bookId = bookId;
    r.title = title;
    r.pageCount = int(titles.size());
    r.message = QStringLiteral("导入成功（%1 章）").arg(titles.size());
    return r;
}

bool ImportService::insertNovel(const QString &title, const QString &storedPath, qint64 fileSize, qint64 modifiedAt,
                                const QString &md5, const QStringList &chapterTitles, const QList<int> &chapterCharCounts,
                                const QString &author, const QString &publishedOn,
                                qint64 *bookIdOut, QString *error) const
{
    QSqlDatabase sqlDb = m_db.db();
    if (!sqlDb.transaction()) {
        setErr(error, QStringLiteral("开启事务失败：%1").arg(sqlDb.lastError().text()));
        return false;
    }

    BookDao bookDao(m_db);
    FileDao fileDao(m_db);
    ChapterDao chapterDao(m_db);

    Book book;
    book.type = BookType::Novel;
    book.title = title;
    book.author = author;
    book.publishedOn = publishedOn;
    book.sourceKey = QStringLiteral("local");
    const qint64 bookId = bookDao.insert(book, error);
    if (bookId <= 0) {
        sqlDb.rollback();
        return false;
    }

    BookFile file;
    file.bookId = bookId;
    file.path = storedPath;
    file.kind = FileKind::Txt;
    file.fileSize = fileSize;
    file.modifiedAt = modifiedAt;
    file.md5 = md5;
    file.sortOrder = 0;
    file.status = FileStatus::Ok;
    const qint64 fileId = fileDao.add(file, error);
    if (fileId <= 0) {
        sqlDb.rollback();
        return false;
    }

    for (int i = 0; i < chapterTitles.size(); ++i) {
        Chapter chapter;
        chapter.bookId = bookId;
        chapter.fileId = fileId;
        chapter.indexNo = i + 1;
        chapter.title = chapterTitles.at(i);
        chapter.wordCount = i < chapterCharCounts.size() ? chapterCharCounts.at(i) : 0;
        if (chapterDao.add(chapter, error) <= 0) {
            sqlDb.rollback();
            return false;
        }
    }

    if (!sqlDb.commit()) {
        setErr(error, QStringLiteral("提交事务失败：%1").arg(sqlDb.lastError().text()));
        sqlDb.rollback();
        return false;
    }
    if (bookIdOut)
        *bookIdOut = bookId;
    return true;
}