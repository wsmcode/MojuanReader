#include "ImportService.h"

#include "ArchiveExtract.h"
#include "MetadataTools.h"
#include "ZipArchive.h"

#include "../app/LibraryPaths.h"
#include "../data/BookDao.h"
#include "../data/ChapterDao.h"
#include "../data/CoverDao.h"
#include "../data/Database.h"
#include "../data/FileDao.h"
#include "../data/ReadingDao.h"
#include "../reading/ComicDocument.h"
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
#include <QSqlQuery>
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

// ---------------------------------------------------------------------
// 第 14 步：文件丢失后的重新关联辅助
// ---------------------------------------------------------------------

struct InspectedSource
{
    bool ok = false;
    QString error;
    FileKind kind = FileKind::Other;
    QString md5;
    qint64 fileSize = 0;
    qint64 modifiedAt = 0;
    int unitCount = 0;             // 漫画页数 / 小说章节数
    QStringList chapterTitles;
    QList<int> chapterCharCounts;
};

/** 按与导入完全相同的过滤和自然排序扫出文件夹里的图片页 */
bool scanFolderPages(const QString &dirPath, QStringList *relPages, QString *error)
{
    QDir dir(dirPath);
    if (!dir.exists()) {
        setErr(error, QStringLiteral("文件夹不存在"));
        return false;
    }
    relPages->clear();
    QDirIterator it(dirPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString abs = it.next();
        const QString rel = dir.relativeFilePath(abs);
        if (ZipArchive::isIgnoredPath(rel) || !ZipArchive::isImageName(rel))
            continue;
        relPages->append(QDir::fromNativeSeparators(rel));
    }
    std::sort(relPages->begin(), relPages->end(),
              [](const QString &a, const QString &b) { return ZipArchive::naturalLess(a, b); });
    if (relPages->isEmpty()) {
        setErr(error, QStringLiteral("文件夹里没有支持的图片（jpg / png / webp / bmp / gif）"));
        return false;
    }
    return true;
}

/** 校验一个位置能否作为这本书的源：类型一致、内容可读，并算出最新指纹 / 页数或章节 */
bool inspectSource(const QString &path, FileKind expectedKind, const QString &zipEncoding, InspectedSource *out)
{
    out->ok = false;
    const QFileInfo info(path);
    if (path.isEmpty() || !info.exists()) {
        out->error = QStringLiteral("文件不存在");
        return false;
    }

    if (expectedKind == FileKind::Folder) {
        if (!info.isDir()) {
            out->error = QStringLiteral("原来记录的是漫画文件夹，请选择一个文件夹");
            return false;
        }
        QStringList pages;
        QString err;
        if (!scanFolderPages(path, &pages, &err)) {
            out->error = err;
            return false;
        }
        qint64 totalSize = 0;
        if (!fingerprintFolder(path, pages, &out->md5, &totalSize, &err)) {
            out->error = err;
            return false;
        }
        out->ok = true;
        out->kind = FileKind::Folder;
        out->fileSize = totalSize;
        out->modifiedAt = info.lastModified().toSecsSinceEpoch();
        out->unitCount = pages.size();
        return true;
    }

    if (!info.isFile()) {
        out->error = QStringLiteral("这里不是文件，请选择对应的文件");
        return false;
    }

    if (expectedKind == FileKind::Txt) {
        const QString suffix = info.suffix().toLower();
        if (suffix != QLatin1String("txt")) {
            out->error = QStringLiteral("原来记录的是 TXT 小说，请选择 .txt 文件");
            return false;
        }
        QString err;
        if (!md5OfFile(path, &out->md5, &out->fileSize, &out->modifiedAt, &err)) {
            out->error = err;
            return false;
        }
        const QString text = NovelDocument::readTextFile(path, &err);
        if (text.isEmpty()) {
            out->error = err.isEmpty() ? QStringLiteral("文本为空") : err;
            return false;
        }
        QStringList bodies;
        NovelDocument::splitChapters(text, &out->chapterTitles, &bodies);
        if (out->chapterTitles.isEmpty()) {
            out->error = QStringLiteral("没有可读取的文本内容");
            return false;
        }
        out->chapterCharCounts.clear();
        for (const QString &body : bodies) {
            int n = 0;
            for (const QChar ch : body) {
                if (!ch.isSpace())
                    ++n;
            }
            out->chapterCharCounts.append(n);
        }
        out->ok = true;
        out->kind = FileKind::Txt;
        out->unitCount = out->chapterTitles.size();
        return true;
    }

    if (expectedKind == FileKind::Zip || expectedKind == FileKind::Cbz) {
        const QString suffix = info.suffix().toLower();
        if (suffix != QLatin1String("zip") && suffix != QLatin1String("cbz")) {
            out->error = QStringLiteral("原来记录的是 ZIP / CBZ 漫画包，请选择 .zip 或 .cbz 文件");
            return false;
        }
        QString err;
        if (!md5OfFile(path, &out->md5, &out->fileSize, &out->modifiedAt, &err)) {
            out->error = err;
            return false;
        }
        ZipArchive zip;
        if (!zip.open(path, zipEncoding, &err)) {
            out->error = QStringLiteral("无法解析压缩包：%1").arg(err);
            return false;
        }
        const QList<ZipArchive::Entry> pages = zip.imageEntries();
        if (pages.isEmpty() || zip.hasNestedArchive()) {
            out->error = QStringLiteral("压缩包里没有可直接阅读的图片（jpg / png / webp / bmp / gif）");
            return false;
        }
        out->ok = true;
        out->kind = suffix == QLatin1String("cbz") ? FileKind::Cbz : FileKind::Zip;
        out->unitCount = pages.size();
        return true;
    }

    out->error = QStringLiteral("暂不支持重新关联这种文件类型");
    return false;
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

bool ImportService::sourceExists(const BookFile &file)
{
    if (file.path.trimmed().isEmpty())
        return false;
    const QFileInfo info(file.path);
    if (!info.exists())
        return false;
    switch (file.kind) {
    case FileKind::Folder: return info.isDir();
    case FileKind::Txt:
    case FileKind::Zip:
    case FileKind::Cbz:    return info.isFile();
    default:               return true;
    }
}

SourceRelinkResult ImportService::refreshBookSource(qint64 bookId, qint64 fileId) const
{
    SourceRelinkResult r;
    if (!m_db.isOpen()) {
        r.error = QStringLiteral("书库数据库未打开");
        return r;
    }
    const std::optional<Book> book = BookDao(m_db).findById(bookId);
    if (!book) {
        r.error = QStringLiteral("找不到这本书（可能已被移出书库）");
        return r;
    }
    const QList<BookFile> files = FileDao(m_db).listByBook(bookId);
    if (files.isEmpty()) {
        r.error = QStringLiteral("这本书没有文件记录，无法重新检测");
        return r;
    }
    std::optional<BookFile> target;
    for (const BookFile &f : files) {
        if (fileId <= 0 || f.id == fileId) {
            target = f;
            break;
        }
    }
    if (!target) {
        r.error = QStringLiteral("找不到这条文件记录");
        return r;
    }
    BookFile file = *target;
    r.path = file.path.trimmed().isEmpty() ? QString() : QDir::cleanPath(file.path);
    if (!sourceExists(file)) {
        r.missing = true;
        r.message = QStringLiteral("原位置找不到文件");
        if (file.status != FileStatus::Missing)
            FileDao(m_db).setStatus(file.id, FileStatus::Missing, nullptr);
        return r;
    }
    return applyRelink(bookId, *book, file, r.path, false);
}

SourceRelinkResult ImportService::relocateBookSource(qint64 bookId, qint64 fileId, const QString &newPath) const
{
    SourceRelinkResult r;
    r.relocated = true;
    if (!m_db.isOpen()) {
        r.error = QStringLiteral("书库数据库未打开");
        return r;
    }
    if (newPath.trimmed().isEmpty()) {
        r.error = QStringLiteral("没有选择新的存储位置");
        return r;
    }
    const std::optional<Book> book = BookDao(m_db).findById(bookId);
    if (!book) {
        r.error = QStringLiteral("找不到这本书（可能已被移出书库）");
        return r;
    }
    const QList<BookFile> files = FileDao(m_db).listByBook(bookId);
    std::optional<BookFile> target;
    for (const BookFile &f : files) {
        if (fileId <= 0 || f.id == fileId) {
            target = f;
            break;
        }
    }
    if (!target) {
        r.error = QStringLiteral("找不到这本书的文件记录，无法重新关联");
        return r;
    }
    const QString clean = QDir::cleanPath(QFileInfo(newPath).absoluteFilePath());
    r.path = clean;
    if (!QFileInfo::exists(clean)) {
        r.missing = true;
        r.error = QStringLiteral("选择的位置不存在或已无法访问");
        return r;
    }
    return applyRelink(bookId, *book, *target, clean, true);
}

SourceRelinkResult ImportService::ignoreMismatchedSource(qint64 bookId) const
{
    SourceRelinkResult r;
    if (!m_db.isOpen()) {
        r.error = QStringLiteral("书库数据库未打开");
        return r;
    }
    const std::optional<Book> book = BookDao(m_db).findById(bookId);
    if (!book) {
        r.error = QStringLiteral("找不到这本书（可能已被移出书库）");
        return r;
    }
    if (book->sourceMismatch <= 0) {
        r.error = QStringLiteral("这本书当前没有文件与元数据不符的标记");
        return r;
    }
    if (book->sourceMismatch >= 2) {
        r.mismatch = true;
        r.mismatchLevel = 2;
        r.error = QStringLiteral("书名对不上属于严重不符，这个标记不能忽略；请重新检测或重新选择位置");
        return r;
    }
    QString error;
    if (!BookDao(m_db).setSourceMismatch(bookId, 0, QString(), QString(), QString(), &error)) {
        r.error = QStringLiteral("清除标记失败：%1").arg(error);
        return r;
    }
    r.ok = true;
    r.changed = true;
    r.message = QStringLiteral("已忽略元数据不符标记（文件、元数据与阅读进度保持不变）");
    return r;
}

SourceRelinkResult ImportService::applyRelink(qint64 bookId, const Book &book, BookFile file,
                                              const QString &path, bool locationChanged) const
{
    SourceRelinkResult r;
    r.path = path;
    r.relocated = locationChanged;

    InspectedSource src;
    if (!inspectSource(path, file.kind, m_options.zipEncoding, &src)) {
        r.error = src.error;
        return r;
    }

    // 同一份内容已经属于另一本书：只作为「元数据不符」标记（可忽略），不拒绝关联
    QString duplicateTitle;
    qint64 duplicateBookId = 0;
    const QList<BookFile> sameMd5 = FileDao(m_db).findByMd5(src.md5);
    for (const BookFile &other : sameMd5) {
        if (other.bookId == bookId)
            continue;
        duplicateBookId = other.bookId;
        if (const std::optional<Book> otherBook = BookDao(m_db).findById(other.bookId))
            duplicateTitle = otherBook->title;
        break;
    }

    // 候选文件只提供文件名解析出的标题；与本书书名 / 原名都对不上属于严重不符（不可忽略）
    const QString stem = MetadataTools::rawStemFromPath(path, src.kind == FileKind::Folder);
    const MetadataTools::FilenameInfo parsedName = MetadataTools::parseFilenameStem(stem);
    const QString candidateTitle = parsedName.title.trimmed().isEmpty()
            ? stem.trimmed() : parsedName.title.trimmed();
    auto normalizedTitle = [](const QString &raw) {
        const QString simplified = MetadataTools::toSimplified(raw).toLower();
        QString out;
        for (const QChar ch : simplified) {
            if (ch.isLetterOrNumber())
                out.append(ch);
        }
        return out;
    };
    const QString candNorm = normalizedTitle(candidateTitle);
    const QString bookNorm = normalizedTitle(book.title);
    const QString originalNorm = normalizedTitle(book.originalTitle);
    const bool titleMatches = !candNorm.isEmpty()
            && (candNorm == bookNorm || (!originalNorm.isEmpty() && candNorm == originalNorm));

    const QList<Chapter> oldChapters = ChapterDao(m_db).listByBook(bookId);
    int oldUnitCount = 0;
    if (!oldChapters.isEmpty())
        oldUnitCount = book.type == BookType::Novel ? oldChapters.size() : oldChapters.first().wordCount;
    const bool unitsChanged = oldUnitCount > 0 && src.unitCount != oldUnitCount;

    // 分级：2 = 书名不符（不可忽略）；1 = 页数 / 章节数不同或与另一本书内容相同（可忽略）
    int mismatchLevel = 0;
    QStringList reasons;
    if (!titleMatches) {
        mismatchLevel = 2;
        reasons << QStringLiteral("文件名标题《%1》与本书书名《%2》不一致").arg(candidateTitle, book.title);
    }
    if (unitsChanged) {
        mismatchLevel = qMax(mismatchLevel, 1);
        if (book.type == BookType::Comic) {
            reasons << QStringLiteral("页数与记录不一致：原 %1 页，当前 %2 页").arg(oldUnitCount).arg(src.unitCount);
        } else {
            reasons << QStringLiteral("章节数与记录不一致：原 %1 章，当前 %2 章").arg(oldUnitCount).arg(src.unitCount);
        }
    }
    if (duplicateBookId > 0) {
        mismatchLevel = qMax(mismatchLevel, 1);
        reasons << (duplicateTitle.isEmpty()
                    ? QStringLiteral("同一文件内容已关联到另一本书（条目 #%1）").arg(duplicateBookId)
                    : QStringLiteral("同一文件内容已关联到《%1》").arg(duplicateTitle));
    }

    QList<Chapter> newChapters;
    if (book.type == BookType::Comic) {
        Chapter c;
        c.bookId = bookId;
        c.fileId = file.id;
        c.indexNo = 1;
        c.title = !oldChapters.isEmpty() && !oldChapters.first().title.trimmed().isEmpty()
                ? oldChapters.first().title : QStringLiteral("全一话");
        c.wordCount = src.unitCount;
        newChapters.append(c);
    } else {
        for (int i = 0; i < src.chapterTitles.size(); ++i) {
            Chapter c;
            c.bookId = bookId;
            c.fileId = file.id;
            c.indexNo = i + 1;
            c.title = src.chapterTitles.at(i);
            c.wordCount = i < src.chapterCharCounts.size() ? src.chapterCharCounts.at(i) : 0;
            newChapters.append(c);
        }
    }

    bool chaptersChanged = oldChapters.size() != newChapters.size();
    if (!chaptersChanged) {
        for (int i = 0; i < newChapters.size(); ++i) {
            if (oldChapters.at(i).title != newChapters.at(i).title
                || oldChapters.at(i).wordCount != newChapters.at(i).wordCount
                || oldChapters.at(i).fileId != newChapters.at(i).fileId) {
                chaptersChanged = true;
                break;
            }
        }
    }
    const bool changed = QDir::cleanPath(file.path) != path
            || file.kind != src.kind
            || file.fileSize != src.fileSize
            || file.md5 != src.md5
            || oldUnitCount != src.unitCount
            || chaptersChanged;

    const BookFile oldFile = file;
    file.path = path;
    file.kind = src.kind;
    file.fileSize = src.fileSize;
    file.modifiedAt = src.modifiedAt;
    file.md5 = src.md5;
    file.status = FileStatus::Ok;

    QString error;
    if (!FileDao(m_db).update(file, &error)) {
        r.error = QStringLiteral("更新文件记录失败：%1").arg(error);
        return r;
    }
    if (!ChapterDao(m_db).replaceForBook(bookId, newChapters, &error)) {
        FileDao(m_db).update(oldFile, nullptr);   // 尽量回滚文件记录，保持原样
        r.error = QStringLiteral("更新页数 / 章节信息失败：%1").arg(error);
        return r;
    }

    // 阅读进度按“整本百分比”保留；页数 / 章节数变少时把位置夹回有效范围
    ReadingDao reading(m_db);
    if (const std::optional<ReadingProgress> saved = reading.progressFor(bookId)) {
        ReadingProgress prog = *saved;
        bool progressChanged = false;
        if (prog.fileId != file.id) {
            prog.fileId = file.id;
            progressChanged = true;
        }
        if (book.type == BookType::Comic) {
            const int pages = qMax(0, src.unitCount);
            if (prog.pageCount != pages) {
                prog.pageCount = pages;
                progressChanged = true;
            }
            if (pages > 0) {
                const int clamped = qBound(0, prog.pageIndex, pages - 1);
                if (clamped != prog.pageIndex) {
                    prog.pageIndex = clamped;
                    if (!prog.finished) {
                        prog.percent = (clamped + 1) * 100.0 / pages;
                    }
                    progressChanged = true;
                }
            } else {
                prog.pageIndex = 0;
                prog.percent = 0.0;
                if (prog.finished) {
                    prog.finished = false;
                    progressChanged = true;
                }
            }
        } else {
            const int chapters = src.unitCount;
            if (chapters > 0) {
                const int clamped = qBound(0, prog.chapterIndex, chapters - 1);
                if (clamped != prog.chapterIndex) {
                    prog.chapterIndex = clamped;
                    prog.position = qBound(0.0, prog.position, 1.0);
                    progressChanged = true;
                }
            } else {
                prog.chapterIndex = 0;
                prog.position = 0.0;
                progressChanged = true;
            }
            if (prog.chapterId != 0) {
                // chapters 已整本替换，旧 chapter_id 不再指向有效章节；阅读窗口按 chapterIndex + position 恢复
                prog.chapterId = 0;
                progressChanged = true;
            }
        }
        if (progressChanged) {
            prog.updatedAt = QDateTime::currentSecsSinceEpoch();
            reading.saveProgress(prog, nullptr);
        }
    }

    const QString detail = reasons.join(QStringLiteral("；"));
    BookDao(m_db).setSourceMismatch(bookId, mismatchLevel, path, candidateTitle, detail, nullptr);
    r.ok = true;
    r.changed = changed || mismatchLevel > 0 || book.sourceMismatch != mismatchLevel;
    r.unitCount = src.unitCount;
    r.candidateTitle = candidateTitle;
    r.mismatch = mismatchLevel > 0;
    r.mismatchLevel = mismatchLevel;
    r.mismatchDetail = detail;
    if (mismatchLevel >= 2) {
        r.message = QStringLiteral("文件已关联，但%1。已标记为「书名不符」（不可忽略，仅作提醒，不影响阅读）；"
                                   "如果只是文件名不同，可改成与书名一致后点「重新检测」，或点「重新选择位置…」")
                .arg(detail);
    } else if (mismatchLevel == 1) {
        r.message = QStringLiteral("文件已关联，但%1。已标记为「元数据不符」，可在简介页忽略标记（不影响阅读）")
                .arg(detail);
    } else if (locationChanged && changed) {
        r.message = QStringLiteral("已重新关联到新位置，并按当前文件更新了页数 / 章节（书名、封面和简介保持不变）");
    } else if (locationChanged) {
        r.message = QStringLiteral("已重新关联到新位置，文件内容与书库记录一致");
    } else if (changed) {
        r.message = QStringLiteral("已在原位置重新检测到文件；内容与之前不同，已按当前文件更新页数 / 章节（书名、封面和简介保持不变）");
    } else {
        r.message = QStringLiteral("文件仍在原位置，内容与书库记录一致");
    }
    return r;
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

    // 自动提取的封面也写入封面库，简介页的「封面管理」可查看 / 切换 / 追加其他封面
    if (!coverPath.trimmed().isEmpty()
            && CoverDao(m_db).add(bookId, coverPath, QStringLiteral("auto"), 1, error) <= 0) {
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
// =====================================================================
// 第 15 步：分集（一本书包含多个漫画文件 / 文件夹，每集一条 book_files + 一章）
// =====================================================================

ImportSummary ImportService::importEpisodeBundle(const QString &bookTitle, const QStringList &paths,
                                                 const ProgressCallback &progress) const
{
    ImportSummary summary;
    const int total = paths.size();
    if (total <= 0)
        return summary;

    ImportResult first = importOne(paths.first());
    if (progress)
        progress(1, total, paths.first());
    if (first.status != ImportStatus::Imported) {
        first.message = QStringLiteral("第一集无法导入，未创建合集：%1").arg(first.message);
        summary.results.append(first);
        return summary;
    }

    const qint64 bookId = first.bookId;
    const QString cleanTitle = bookTitle.trimmed();
    QString finalTitle = first.title;
    if (!cleanTitle.isEmpty()) {
        if (const std::optional<Book> found = BookDao(m_db).findById(bookId)) {
            Book book = *found;
            book.title = cleanTitle;
            QString error;
            if (BookDao(m_db).update(book, &error))
                finalTitle = cleanTitle;
        }
    }

    int added = 1;
    int failed = 0;
    int totalPages = first.pageCount;
    for (int i = 1; i < total; ++i) {
        const QString &path = paths.at(i);
        const EpisodeAddResult r = addEpisodeToBook(bookId, path);
        if (r.ok) {
            ++added;
            totalPages += r.pageCount;
        } else {
            ++failed;
            recordQuarantine(path, r.message);
            ImportResult fr;
            fr.sourcePath = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
            fr.status = ImportStatus::Failed;
            fr.bookId = bookId;
            fr.title = finalTitle;
            fr.message = r.message;
            summary.results.append(fr);
        }
        if (progress)
            progress(i + 1, total, path);
    }

    first.title = finalTitle;
    first.pageCount = totalPages;
    first.message = failed == 0
            ? QStringLiteral("已创建合集《%1》，共 %2 集（%3 页）").arg(finalTitle).arg(added).arg(totalPages)
            : QStringLiteral("已创建合集《%1》，成功 %2 集，失败 %3 集").arg(finalTitle).arg(added).arg(failed);
    summary.results.prepend(first);
    return summary;
}

EpisodeAddResult ImportService::addEpisodeToBook(qint64 bookId, const QString &path) const
{
    EpisodeAddResult res;
    const std::optional<Book> book = BookDao(m_db).findById(bookId);
    if (!book || book->type != BookType::Comic) {
        res.message = QStringLiteral("只有漫画可以添加分集");
        return res;
    }
    const QFileInfo info(path);
    if (path.trimmed().isEmpty() || !info.exists()) {
        res.message = QStringLiteral("找不到要导入的分集：%1").arg(QDir::toNativeSeparators(path));
        return res;
    }

    const QString rawName = info.isDir() ? info.fileName() : info.completeBaseName();
    QString kindStr;
    if (info.isDir()) {
        kindStr = QStringLiteral("folder");
    } else {
        const QString suffix = info.suffix().toLower();
        if (suffix == QLatin1String("zip")) kindStr = QStringLiteral("zip");
        else if (suffix == QLatin1String("cbz")) kindStr = QStringLiteral("cbz");
        else {
            res.message = QStringLiteral("分集只支持漫画文件夹、ZIP 或 CBZ 文件");
            return res;
        }
    }

    InspectedSource src;
    if (!inspectSource(path, fileKindFromString(kindStr), m_options.zipEncoding, &src)) {
        res.message = QStringLiteral("无法作为分集导入：%1").arg(src.error);
        return res;
    }
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT md5 FROM book_files WHERE book_id = ?"));
    q.addBindValue(bookId);
    q.exec();
    while (q.next()) {
        if (q.value(0).toString() == src.md5) {
            res.message = QStringLiteral("这一内容已经属于本书的分集，无需重复导入");
            return res;
        }
    }

    const QString ms = QString::number(QDateTime::currentMSecsSinceEpoch());
    QString storedPath;
    QString error;
    if (src.kind == FileKind::Folder) {
        QStringList relPages;
        if (!scanFolderPages(path, &relPages, &error)) {
            res.message = error;
            return res;
        }
        storedPath = LibraryPaths::filesDir(m_root) + QStringLiteral("/ep_") + src.md5.left(12)
                + QLatin1Char('_') + ms + QLatin1Char('/') + (rawName.isEmpty() ? QStringLiteral("分集") : rawName);
        if (!copyFolderPages(path, storedPath, relPages, &error)) {
            res.message = error;
            return res;
        }
    } else {
        const QString dir = LibraryPaths::filesDir(m_root) + QStringLiteral("/ep_") + src.md5.left(12)
                + QLatin1Char('_') + ms;
        storedPath = dir + QLatin1Char('/') + info.fileName();
        if (!copyArchiveFile(path, storedPath, &error)) {
            res.message = error;
            return res;
        }
    }

    const QList<BookFile> existing = FileDao(m_db).listByBook(bookId);
    int nextOrder = 0;
    for (const BookFile &f : existing)
        nextOrder = qMax(nextOrder, f.sortOrder + 1);
    const QList<Chapter> oldChapters = ChapterDao(m_db).listByBook(bookId);

    BookFile file;
    file.bookId = bookId;
    file.path = storedPath;
    file.kind = src.kind;
    file.fileSize = src.fileSize;
    file.modifiedAt = src.modifiedAt;
    file.md5 = src.md5;
    file.sortOrder = nextOrder;
    file.status = FileStatus::Ok;
    file.addedAt = QDateTime::currentSecsSinceEpoch();

    const QString epTitle = rawName.trimmed().isEmpty()
            ? QStringLiteral("第 %1 集").arg(existing.size() + 1) : rawName.trimmed();

    QSqlDatabase db = m_db.db();
    if (!db.transaction()) {
        res.message = QStringLiteral("写入分集失败：%1").arg(db.lastError().text());
        if (QFileInfo(storedPath).isDir()) QDir(storedPath).removeRecursively(); else QFile::remove(storedPath);
        return res;
    }
    qint64 newFileId = FileDao(m_db).add(file, &error);
    if (newFileId <= 0) {
        db.rollback();
        if (QFileInfo(storedPath).isDir()) QDir(storedPath).removeRecursively(); else QFile::remove(storedPath);
        res.message = QStringLiteral("写入分集失败：%1").arg(error);
        return res;
    }
    // 只有一集时原来叫“全一话”，补上分集名方便在阅读器里区分
    if (oldChapters.size() == 1 && oldChapters.first().fileId == existing.value(0).id
            && (oldChapters.first().title == QStringLiteral("全一话") || oldChapters.first().title.trimmed().isEmpty())
            && !existing.isEmpty()) {
        const QFileInfo oldInfo(existing.first().path);
        const QString oldName = existing.first().kind == FileKind::Folder
                ? oldInfo.fileName() : oldInfo.completeBaseName();
        QSqlQuery upd(db);
        upd.prepare(QStringLiteral("UPDATE chapters SET title = ? WHERE id = ?"));
        upd.addBindValue(oldName.trimmed().isEmpty() ? QStringLiteral("第 1 集") : oldName.trimmed());
        upd.addBindValue(oldChapters.first().id);
        upd.exec();
    }
    Chapter chapter;
    chapter.bookId = bookId;
    chapter.fileId = newFileId;
    chapter.indexNo = oldChapters.size() + 1;
    chapter.title = epTitle;
    chapter.wordCount = src.unitCount;
    if (ChapterDao(m_db).add(chapter, &error) <= 0) {
        db.rollback();
        if (QFileInfo(storedPath).isDir()) QDir(storedPath).removeRecursively(); else QFile::remove(storedPath);
        res.message = QStringLiteral("写入分集失败：%1").arg(error);
        return res;
    }
    QSqlQuery touch(db);
    touch.prepare(QStringLiteral("UPDATE books SET updated_at = ? WHERE id = ?"));
    touch.addBindValue(QDateTime::currentSecsSinceEpoch());
    touch.addBindValue(bookId);
    touch.exec();
    if (!db.commit()) {
        db.rollback();
        if (QFileInfo(storedPath).isDir()) QDir(storedPath).removeRecursively(); else QFile::remove(storedPath);
        res.message = QStringLiteral("保存分集失败：%1").arg(db.lastError().text());
        return res;
    }
    res.ok = true;
    res.fileId = newFileId;
    res.pageCount = src.unitCount;
    res.title = epTitle;
    res.message = QStringLiteral("已添加分集「%1」（%2 页）").arg(epTitle).arg(src.unitCount);
    return res;
}

bool ImportService::detachEpisode(qint64 bookId, qint64 fileId, qint64 *newBookIdOut,
                                   QString *message, QString *error) const
{
    auto fail = [error](const QString &msg) {
        setErr(error, msg);
        return false;
    };
    const std::optional<Book> book = BookDao(m_db).findById(bookId);
    if (!book)
        return fail(QStringLiteral("找不到原书籍"));
    const QList<BookFile> files = FileDao(m_db).listByBook(bookId);
    if (files.size() <= 1)
        return fail(QStringLiteral("只剩这一集，不能再移出"));
    std::optional<BookFile> epFile;
    for (const BookFile &f : files) {
        if (f.id == fileId) epFile = f;
    }
    if (!epFile)
        return fail(QStringLiteral("找不到要移出的分集"));
    const QList<Chapter> chapters = ChapterDao(m_db).listByBook(bookId);
    int epChapterIdx = -1;
    for (int i = 0; i < chapters.size(); ++i) {
        if (chapters.at(i).fileId == fileId) {
            epChapterIdx = i;
            break;
        }
    }
    const Chapter *epChapter = epChapterIdx >= 0 ? &chapters.at(epChapterIdx) : nullptr;

    auto fileDisplayName = [](const BookFile &f) {
        const QFileInfo fi(f.path);
        const QString name = f.kind == FileKind::Folder ? fi.fileName() : fi.completeBaseName();
        return name.trimmed();
    };

    // 新书标题直接用这一集自己的标题，不再拼成「整本名 · 分集名」
    QString epTitle;
    if (epChapter && !epChapter->title.trimmed().isEmpty()
            && epChapter->title.trimmed() != QStringLiteral("全一话")) {
        epTitle = epChapter->title.trimmed();
    }
    if (epTitle.isEmpty())
        epTitle = fileDisplayName(*epFile);
    if (epTitle.isEmpty())
        epTitle = QStringLiteral("分集");

    // 旧版合并书没有把分集简介写进 chapters：合并简介按空行分段后正好对应各分集时按顺序取回
    const QStringList descParagraphs = book->description.split(QStringLiteral("\n\n"), Qt::SkipEmptyParts);
    auto resolvedChapterDescription = [&](const Chapter &c, int chapterIdx) -> QString {
        if (!c.description.trimmed().isEmpty())
            return c.description.trimmed();
        if (chapterIdx >= 0 && chapters.size() == files.size()
                && descParagraphs.size() == files.size()) {
            return descParagraphs.at(chapterIdx).trimmed();
        }
        return QString();
    };
    QString epDescription = epChapter ? resolvedChapterDescription(*epChapter, epChapterIdx) : QString();
    if (epDescription.isEmpty() && descParagraphs.size() <= 1)
        epDescription = book->description.trimmed();

    const QString newTitle = epTitle;

    // 从这一集第一页生成新书封面
    QString coverPath;
    {
        ComicDocument doc;
        QString derr;
        if (doc.open(*epFile, m_options.zipEncoding, &derr) && doc.pageCount() > 0) {
            QImage img = doc.image(0, &derr);
            if (!img.isNull()) {
                constexpr int kCoverWidth = 640;
                if (img.width() > kCoverWidth)
                    img = img.scaledToWidth(kCoverWidth, Qt::SmoothTransformation);
                if (img.hasAlphaChannel()) {
                    QImage bg(img.size(), QImage::Format_RGB32);
                    bg.fill(QColor(0xf1, 0xef, 0xe8));
                    QPainter pp(&bg);
                    pp.drawImage(0, 0, img);
                    pp.end();
                    img = bg;
                }
                if (!QDir().mkpath(LibraryPaths::coversDir(m_root)))
                    QDir().mkpath(LibraryPaths::coversDir(m_root));
                coverPath = LibraryPaths::coversDir(m_root) + QStringLiteral("/detach_")
                        + QString::number(bookId) + QLatin1Char('_')
                        + QString::number(QDateTime::currentMSecsSinceEpoch()) + QStringLiteral(".jpg");
                if (!img.save(coverPath, "JPG", 90))
                    coverPath.clear();
            }
        }
    }

    Book nb;
    nb.type = BookType::Comic;
    nb.title = newTitle;
    nb.description = epDescription;
    nb.author = (epChapter && !epChapter->author.trimmed().isEmpty()) ? epChapter->author : book->author;
    nb.originalTitle = (epChapter && !epChapter->originalTitle.trimmed().isEmpty())
            ? epChapter->originalTitle : book->originalTitle;
    nb.publishedOn = (epChapter && !epChapter->publishedOn.trimmed().isEmpty())
            ? epChapter->publishedOn : book->publishedOn;
    nb.coverPath = coverPath;
    nb.sourceKey = book->sourceKey;
    nb.createdAt = QDateTime::currentSecsSinceEpoch();
    nb.updatedAt = nb.createdAt;

    QSqlDatabase db = m_db.db();
    if (!db.transaction())
        return fail(QStringLiteral("移出分集失败：%1").arg(db.lastError().text()));
    QString ierr;
    const qint64 newBookId = BookDao(m_db).insert(nb, &ierr);
    if (newBookId <= 0) {
        db.rollback();
        if (!coverPath.isEmpty()) QFile::remove(coverPath);
        return fail(QStringLiteral("新建独立书籍失败：%1").arg(ierr));
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE book_files SET book_id = ?, sort_order = 0 WHERE id = ? AND book_id = ?"));
    q.addBindValue(newBookId);
    q.addBindValue(fileId);
    q.addBindValue(bookId);
    if (!q.exec() || q.numRowsAffected() != 1) {
        db.rollback();
        if (!coverPath.isEmpty()) QFile::remove(coverPath);
        return fail(QStringLiteral("移出分集失败：无法转移文件记录"));
    }
    if (epChapterIdx >= 0) {
        // 保留这一集自己的标题与元数据，拆出后再合并时仍能原样还原
        q.prepare(QStringLiteral("UPDATE chapters SET book_id = ?, index_no = 1 WHERE id = ? AND book_id = ?"));
        q.addBindValue(newBookId);
        q.addBindValue(epChapter->id);
        q.addBindValue(bookId);
        if (!q.exec() || q.numRowsAffected() != 1) {
            db.rollback();
            if (!coverPath.isEmpty()) QFile::remove(coverPath);
            return fail(QStringLiteral("移出分集失败：无法转移章节记录"));
        }
    } else {
        q.prepare(QStringLiteral(
            "INSERT INTO chapters (book_id, file_id, index_no, title, word_count, description, author, original_title, published_on) "
            "VALUES (?, ?, 1, ?, 0, ?, ?, ?, ?)"));
        q.addBindValue(newBookId);
        q.addBindValue(fileId);
        q.addBindValue(epTitle);
        q.addBindValue(epDescription);
        q.addBindValue(nb.author);
        q.addBindValue(nb.originalTitle);
        q.addBindValue(nb.publishedOn);
        if (!q.exec()) {
            db.rollback();
            if (!coverPath.isEmpty()) QFile::remove(coverPath);
            return fail(QStringLiteral("移出分集失败：无法转移章节记录"));
        }
    }
    // 原书剩余章节重新编号，并同步原书的标题 / 简介：
    // 只剩一集时还原为该集自己的标题和简介；仍有多集时把简介更新为剩余分集简介的合集
    QList<Chapter> remainingChapters;
    QList<int> remainingChapterIdx;
    int idx = 1;
    for (int i = 0; i < chapters.size(); ++i) {
        if (i == epChapterIdx)
            continue;
        const Chapter &c = chapters.at(i);
        q.prepare(QStringLiteral("UPDATE chapters SET index_no = ? WHERE id = ?"));
        q.addBindValue(idx++);
        q.addBindValue(c.id);
        if (!q.exec()) {
            db.rollback();
            if (!coverPath.isEmpty()) QFile::remove(coverPath);
            return fail(QStringLiteral("移出分集失败：无法更新剩余章节顺序"));
        }
        remainingChapters.append(c);
        remainingChapterIdx.append(i);
    }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (remainingChapters.size() == 1) {
        const Chapter &rc = remainingChapters.first();
        QString remTitle = rc.title.trimmed();
        if (remTitle.isEmpty() || remTitle == QStringLiteral("全一话")) {
            for (const BookFile &f : files) {
                if (f.id != fileId) {
                    remTitle = fileDisplayName(f);
                    break;
                }
            }
        }
        if (remTitle.isEmpty())
            remTitle = book->title;
        QString remDesc = resolvedChapterDescription(rc, remainingChapterIdx.first());
        if (remDesc.isEmpty())
            remDesc = book->description;
        const QString remAuthor = !rc.author.trimmed().isEmpty() ? rc.author : book->author;
        const QString remOriginal = !rc.originalTitle.trimmed().isEmpty() ? rc.originalTitle : book->originalTitle;
        const QString remPublished = !rc.publishedOn.trimmed().isEmpty() ? rc.publishedOn : book->publishedOn;
        q.prepare(QStringLiteral(
            "UPDATE books SET title = ?, description = ?, author = ?, original_title = ?, published_on = ?, updated_at = ? WHERE id = ?"));
        q.addBindValue(remTitle);
        q.addBindValue(remDesc);
        q.addBindValue(remAuthor);
        q.addBindValue(remOriginal);
        q.addBindValue(remPublished);
        q.addBindValue(now);
        q.addBindValue(bookId);
        if (!q.exec()) {
            db.rollback();
            if (!coverPath.isEmpty()) QFile::remove(coverPath);
            return fail(QStringLiteral("移出分集失败：无法更新原书信息"));
        }
    } else if (!remainingChapters.isEmpty()) {
        QStringList remDescriptions;
        for (int i = 0; i < remainingChapters.size(); ++i) {
            const QString d = resolvedChapterDescription(remainingChapters.at(i), remainingChapterIdx.at(i));
            if (!d.isEmpty() && !remDescriptions.contains(d))
                remDescriptions << d;
        }
        if (!remDescriptions.isEmpty()) {
            q.prepare(QStringLiteral("UPDATE books SET description = ?, updated_at = ? WHERE id = ?"));
            q.addBindValue(remDescriptions.join(QStringLiteral("\n\n")));
            q.addBindValue(now);
            q.addBindValue(bookId);
        } else {
            q.prepare(QStringLiteral("UPDATE books SET updated_at = ? WHERE id = ?"));
            q.addBindValue(now);
            q.addBindValue(bookId);
        }
        if (!q.exec()) {
            db.rollback();
            if (!coverPath.isEmpty()) QFile::remove(coverPath);
            return fail(QStringLiteral("移出分集失败：无法更新原书简介"));
        }
    }
    if (!coverPath.isEmpty())
        CoverDao(m_db).add(newBookId, coverPath, QStringLiteral("auto"), 1, nullptr);
    if (!db.commit()) {
        db.rollback();
        if (!coverPath.isEmpty()) QFile::remove(coverPath);
        return fail(QStringLiteral("保存移出结果失败：%1").arg(db.lastError().text()));
    }
    if (newBookIdOut)
        *newBookIdOut = newBookId;
    if (message)
        *message = QStringLiteral("已把分集「%1」移出为独立书籍《%2》").arg(epTitle, newTitle);
    return true;
}

bool ImportService::renameEpisode(qint64 bookId, qint64 fileId, const QString &title, QString *error) const
{
    const QString clean = title.trimmed();
    if (clean.isEmpty()) {
        setErr(error, QStringLiteral("分集名称不能为空"));
        return false;
    }
    QSqlDatabase db = m_db.db();
    if (!db.transaction()) {
        setErr(error, QStringLiteral("修改分集名称失败：%1").arg(db.lastError().text()));
        return false;
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE chapters SET title = ? WHERE book_id = ? AND file_id = ?"));
    q.addBindValue(clean);
    q.addBindValue(bookId);
    q.addBindValue(fileId);
    if (!q.exec() || q.numRowsAffected() < 1) {
        db.rollback();
        setErr(error, QStringLiteral("修改分集名称失败：找不到这一集"));
        return false;
    }
    q.prepare(QStringLiteral("UPDATE books SET updated_at = ? WHERE id = ?"));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(bookId);
    q.exec();
    if (!db.commit()) {
        db.rollback();
        setErr(error, QStringLiteral("保存分集名称失败：%1").arg(db.lastError().text()));
        return false;
    }
    return true;
}

bool ImportService::reorderEpisodes(qint64 bookId, const QList<qint64> &orderedFileIds, QString *error) const
{
    QList<BookFile> files = FileDao(m_db).listByBook(bookId);
    if (files.size() <= 1)
        return true;
    QHash<qint64, BookFile> byId;
    for (const BookFile &f : files)
        byId.insert(f.id, f);
    QList<BookFile> ordered;
    ordered.reserve(files.size());
    for (qint64 id : orderedFileIds) {
        auto it = byId.find(id);
        if (it != byId.end()) {
            ordered.append(it.value());
            byId.erase(it);
        }
    }
    // 未出现在 orderedFileIds 里的分集保持原顺序补在末尾，避免漏掉
    for (const BookFile &f : files) {
        if (byId.contains(f.id))
            ordered.append(f);
    }
    QSqlDatabase db = m_db.db();
    if (!db.transaction()) {
        setErr(error, QStringLiteral("调整分集顺序失败：%1").arg(db.lastError().text()));
        return false;
    }
    QSqlQuery q(db);
    for (int i = 0; i < ordered.size(); ++i) {
        q.prepare(QStringLiteral("UPDATE book_files SET sort_order = ? WHERE id = ? AND book_id = ?"));
        q.addBindValue(i);
        q.addBindValue(ordered.at(i).id);
        q.addBindValue(bookId);
        if (!q.exec()) {
            db.rollback();
            setErr(error, QStringLiteral("调整分集顺序失败：%1").arg(q.lastError().text()));
            return false;
        }
        q.prepare(QStringLiteral("UPDATE chapters SET index_no = ? WHERE book_id = ? AND file_id = ?"));
        q.addBindValue(i + 1);
        q.addBindValue(bookId);
        q.addBindValue(ordered.at(i).id);
        q.exec();
    }
    q.prepare(QStringLiteral("UPDATE books SET updated_at = ? WHERE id = ?"));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(bookId);
    q.exec();
    if (!db.commit()) {
        db.rollback();
        setErr(error, QStringLiteral("保存分集顺序失败：%1").arg(db.lastError().text()));
        return false;
    }
    return true;
}

bool ImportService::moveEpisode(qint64 bookId, qint64 fileId, int delta, QString *error) const
{
    if (delta == 0)
        return true;
    QList<BookFile> files = FileDao(m_db).listByBook(bookId);
    if (files.size() <= 1) {
        setErr(error, QStringLiteral("只有一集，无需调整顺序"));
        return false;
    }
    int from = -1;
    for (int i = 0; i < files.size(); ++i) {
        if (files.at(i).id == fileId) {
            from = i;
            break;
        }
    }
    if (from < 0) {
        setErr(error, QStringLiteral("找不到这一集"));
        return false;
    }
    const int to = qBound(0, from + delta, files.size() - 1);
    if (to == from)
        return true;
    files.swapItemsAt(from, to);
    QSqlDatabase db = m_db.db();
    if (!db.transaction()) {
        setErr(error, QStringLiteral("调整分集顺序失败：%1").arg(db.lastError().text()));
        return false;
    }
    QSqlQuery q(db);
    for (int i = 0; i < files.size(); ++i) {
        q.prepare(QStringLiteral("UPDATE book_files SET sort_order = ? WHERE id = ? AND book_id = ?"));
        q.addBindValue(i);
        q.addBindValue(files.at(i).id);
        q.addBindValue(bookId);
        if (!q.exec()) {
            db.rollback();
            setErr(error, QStringLiteral("调整分集顺序失败：%1").arg(q.lastError().text()));
            return false;
        }
        q.prepare(QStringLiteral("UPDATE chapters SET index_no = ? WHERE book_id = ? AND file_id = ?"));
        q.addBindValue(i + 1);
        q.addBindValue(bookId);
        q.addBindValue(files.at(i).id);
        q.exec();
    }
    q.prepare(QStringLiteral("UPDATE books SET updated_at = ? WHERE id = ?"));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(bookId);
    q.exec();
    if (!db.commit()) {
        db.rollback();
        setErr(error, QStringLiteral("保存分集顺序失败：%1").arg(db.lastError().text()));
        return false;
    }
    return true;
}
