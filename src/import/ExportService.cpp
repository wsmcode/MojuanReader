#include "ExportService.h"

#include "reading/ComicDocument.h"
#include "reading/NovelDocument.h"
#include "import/ZipArchive.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringList>

#include <algorithm>

#include <zlib.h>

namespace {

QString sanitizeName(const QString &raw)
{
    QString s = raw.trimmed();
    if (s.isEmpty())
        s = QStringLiteral("未命名");
    static const QString bad = QStringLiteral("\\/:*?\"<>|\r\n\t");
    for (QChar &c : s) {
        if (bad.contains(c) || c.unicode() < 0x20)
            c = QLatin1Char('_');
    }
    while (s.endsWith(QLatin1Char('.')) || s.endsWith(QLatin1Char(' ')))
        s.chop(1);
    if (s.isEmpty())
        s = QStringLiteral("未命名");
    return s;
}

QString uniquePath(const QString &path, bool isDir)
{
    if (!QFileInfo::exists(path))
        return path;
    const QFileInfo info(path);
    const QString base = isDir ? info.absoluteFilePath() : info.absolutePath() + QLatin1Char('/') + info.completeBaseName();
    const QString suffix = isDir ? QString() : QLatin1Char('.') + info.suffix();
    for (int n = 2; n < 10000; ++n) {
        const QString cand = QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(suffix);
        if (!QFileInfo::exists(cand))
            return cand;
    }
    return path;
}

bool copyFolderRecursive(const QString &srcDir, const QString &destDir, QString *error)
{
    QDir src(srcDir);
    if (!src.exists()) {
        if (error) *error = QStringLiteral("原文件夹不存在");
        return false;
    }
    if (!QDir().mkpath(destDir)) {
        if (error) *error = QStringLiteral("无法创建导出目录");
        return false;
    }
    QDirIterator it(srcDir, QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString abs = it.next();
        const QString rel = src.relativeFilePath(abs);
        const QString dest = QDir(destDir).filePath(rel);
        if (!QDir().mkpath(QFileInfo(dest).absolutePath())) {
            if (error) *error = QStringLiteral("无法创建子目录：%1").arg(rel);
            return false;
        }
        if (!QFile::copy(abs, dest)) {
            if (error) *error = QStringLiteral("复制文件失败：%1").arg(rel);
            return false;
        }
    }
    return true;
}

const BookFile *firstAvailable(const QList<BookFile> &files)
{
    for (const BookFile &f : files) {
        if (f.status == FileStatus::Ok && QFileInfo::exists(f.path))
            return &f;
    }
    for (const BookFile &f : files) {
        if (QFileInfo::exists(f.path))
            return &f;
    }
    for (const BookFile &f : files) {
        if (f.status == FileStatus::Ok)
            return &f;
    }
    return files.isEmpty() ? nullptr : &files.first();
}

// 把整个漫画源按页序收集成 (页文件名, 原始字节)，不重新编码，避免画质损失
bool collectComicPages(const BookFile &file, const QString &zipEncoding,
                       QList<QPair<QString, QByteArray>> *pages, QString *error)
{
    if (file.kind == FileKind::Folder) {
        QDir dir(file.path);
        if (!dir.exists()) {
            if (error) *error = QStringLiteral("原文件夹不存在：%1").arg(QDir::toNativeSeparators(file.path));
            return false;
        }
        QStringList relPages;
        QDirIterator it(file.path, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString abs = it.next();
            const QString rel = dir.relativeFilePath(abs);
            if (ZipArchive::isIgnoredPath(rel) || !ZipArchive::isImageName(rel))
                continue;
            relPages.append(QDir::fromNativeSeparators(rel));
        }
        std::sort(relPages.begin(), relPages.end(), [](const QString &a, const QString &b) {
            return ZipArchive::naturalLess(a, b);
        });
        if (relPages.isEmpty()) {
            if (error) *error = QStringLiteral("文件夹里没有可导出的图片");
            return false;
        }
        int idx = 1;
        for (const QString &rel : relPages) {
            QFile f(dir.filePath(rel));
            if (!f.open(QIODevice::ReadOnly)) {
                if (error) *error = QStringLiteral("读取图片失败：%1").arg(rel);
                return false;
            }
            const QString ext = QFileInfo(rel).suffix().toLower();
            const QString name = QStringLiteral("%1.%2").arg(idx, 4, 10, QLatin1Char('0')).arg(ext.isEmpty() ? QStringLiteral("jpg") : ext);
            pages->append({name, f.readAll()});
            ++idx;
        }
        return true;
    }

    if (file.kind == FileKind::Zip || file.kind == FileKind::Cbz) {
        ZipArchive zip;
        QString zerr;
        if (!zip.open(file.path, zipEncoding.isEmpty() ? QStringLiteral("auto") : zipEncoding, &zerr)) {
            if (error) *error = QStringLiteral("无法读取压缩包：%1").arg(zerr);
            return false;
        }
        const QList<ZipArchive::Entry> entries = zip.imageEntries();
        if (entries.isEmpty()) {
            if (error) *error = QStringLiteral("压缩包里没有可导出的图片");
            return false;
        }
        int idx = 1;
        for (const ZipArchive::Entry &e : entries) {
            QString rerr;
            const QByteArray bytes = zip.read(e, 256LL * 1024 * 1024, &rerr);
            if (bytes.isEmpty()) {
                if (error) *error = QStringLiteral("读取第 %1 页失败：%2").arg(idx).arg(rerr);
                return false;
            }
            const QString ext = QFileInfo(e.name).suffix().toLower();
            const QString name = QStringLiteral("%1.%2").arg(idx, 4, 10, QLatin1Char('0')).arg(ext.isEmpty() ? QStringLiteral("jpg") : ext);
            pages->append({name, bytes});
            ++idx;
        }
        return true;
    }

    if (error) *error = QStringLiteral("该文件类型不支持默认导出");
    return false;
}

void appendU32(QByteArray &out, quint32 v)
{
    out.append(char(v & 0xff));
    out.append(char((v >> 8) & 0xff));
    out.append(char((v >> 16) & 0xff));
    out.append(char((v >> 24) & 0xff));
}

void appendU16(QByteArray &out, quint16 v)
{
    out.append(char(v & 0xff));
    out.append(char((v >> 8) & 0xff));
}

// 写出只用 stored(0) 的 ZIP/CBZ：图片本身已压缩，直接存放最安全也最快
bool writeStoredZip(const QString &destPath, const QList<QPair<QString, QByteArray>> &entries, QString *error)
{
    QSaveFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("无法创建导出文件：%1").arg(out.errorString());
        return false;
    }

    struct Central { QByteArray name; quint32 crc = 0; quint32 size = 0; quint32 offset = 0; };
    QList<Central> centrals;
    quint32 offset = 0;
    for (const auto &entry : entries) {
        const QByteArray name = entry.first.toUtf8();
        const QByteArray &data = entry.second;
        const quint32 crc = quint32(::crc32(0L, reinterpret_cast<const Bytef *>(data.constData()),
                                           uInt(data.size())));
        QByteArray local;
        appendU32(local, 0x04034b50u);
        appendU16(local, 20);
        appendU16(local, 0x0800);       // UTF-8 文件名
        appendU16(local, 0);            // stored
        appendU16(local, 0);            // time
        appendU16(local, 0);            // date
        appendU32(local, crc);
        appendU32(local, quint32(data.size()));
        appendU32(local, quint32(data.size()));
        appendU16(local, quint16(name.size()));
        appendU16(local, 0);
        local.append(name);
        if (out.write(local) != local.size() || out.write(data) != data.size()) {
            if (error) *error = QStringLiteral("写入导出文件失败：%1").arg(out.errorString());
            out.cancelWriting();
            return false;
        }
        Central c;
        c.name = name;
        c.crc = crc;
        c.size = quint32(data.size());
        c.offset = offset;
        centrals.append(c);
        offset += quint32(local.size()) + quint32(data.size());
    }

    const quint32 cdStart = offset;
    quint32 cdSize = 0;
    for (const Central &c : centrals) {
        QByteArray h;
        appendU32(h, 0x02014b50u);
        appendU16(h, 20);
        appendU16(h, 20);
        appendU16(h, 0x0800);
        appendU16(h, 0);
        appendU16(h, 0);
        appendU16(h, 0);
        appendU32(h, c.crc);
        appendU32(h, c.size);
        appendU32(h, c.size);
        appendU16(h, quint16(c.name.size()));
        appendU16(h, 0);
        appendU16(h, 0);
        appendU16(h, 0);
        appendU16(h, 0);
        appendU32(h, 0);
        appendU32(h, c.offset);
        h.append(c.name);
        if (out.write(h) != h.size()) {
            if (error) *error = QStringLiteral("写入压缩包目录失败：%1").arg(out.errorString());
            out.cancelWriting();
            return false;
        }
        cdSize += quint32(h.size());
    }

    QByteArray eocd;
    appendU32(eocd, 0x06054b50u);
    appendU16(eocd, 0);
    appendU16(eocd, 0);
    appendU16(eocd, quint16(centrals.size()));
    appendU16(eocd, quint16(centrals.size()));
    appendU32(eocd, cdSize);
    appendU32(eocd, cdStart);
    appendU16(eocd, 0);
    if (out.write(eocd) != eocd.size() || !out.commit()) {
        if (error) *error = QStringLiteral("保存导出文件失败：%1").arg(out.errorString());
        return false;
    }
    return true;
}

} // namespace

ExportService::Result ExportService::exportBook(const Book &book, const QList<BookFile> &files, Mode mode,
                                                const QString &targetPath) const
{
    Result r;
    const BookFile *file = firstAvailable(files);
    if (!file) {
        r.message = QStringLiteral("找不到可导出的原始文件记录");
        return r;
    }
    if (targetPath.trimmed().isEmpty()) {
        r.message = QStringLiteral("没有选择导出位置");
        return r;
    }
    const QFileInfo targetInfo(targetPath);
    if (mode == Mode::Direct) {
        if (!targetInfo.exists() || !targetInfo.isDir()) {
            r.message = QStringLiteral("导出目录不存在：%1").arg(QDir::toNativeSeparators(targetPath));
            return r;
        }
        if (!QFileInfo::exists(file->path)) {
            r.message = QStringLiteral("原始文件丢失（原位置：%1）").arg(QDir::toNativeSeparators(file->path));
            return r;
        }
        const QFileInfo srcInfo(file->path);
        if (!srcInfo.isDir() && srcInfo.suffix().toLower() == QLatin1String("txt") && book.type == BookType::Comic) {
            // 允许按文件原样复制；不额外限制
        }
        if (srcInfo.isDir()) {
            QString base = srcInfo.fileName();
            if (base.trimmed().isEmpty())
                base = book.title;
            const QString dest = uniquePath(QDir(targetPath).filePath(sanitizeName(base)), true);
            QString error;
            if (!copyFolderRecursive(srcInfo.absoluteFilePath(), dest, &error)) {
                r.message = QStringLiteral("直接导出失败：%1").arg(error);
                return r;
            }
            r.ok = true;
            r.outputPath = dest;
            r.message = QStringLiteral("已直接导出文件夹到：%1").arg(QDir::toNativeSeparators(dest));
            return r;
        }
        const QString dest = uniquePath(QDir(targetPath).filePath(srcInfo.fileName()), false);
        if (!QFile::copy(srcInfo.absoluteFilePath(), dest)) {
            r.message = QStringLiteral("直接导出失败：无法复制到 %1").arg(QDir::toNativeSeparators(dest));
            return r;
        }
        r.ok = true;
        r.outputPath = dest;
        r.message = QStringLiteral("已直接导出文件到：%1").arg(QDir::toNativeSeparators(dest));
        return r;
    }

    // ---- 默认导出 ----
    if (book.type == BookType::Novel) {
        NovelDocument doc;
        QString error;
        if (!doc.open(*file, &error)) {
            r.message = QStringLiteral("默认导出失败：%1").arg(error);
            return r;
        }
        QString text;
        if (!book.title.trimmed().isEmpty())
            text += book.title.trimmed() + QStringLiteral("\n\n");
        for (int i = 0; i < doc.chapterCount(); ++i) {
            const QString title = doc.chapterTitle(i).trimmed();
            if (!title.isEmpty() && title != QStringLiteral("全文"))
                text += title + QStringLiteral("\n\n");
            text += doc.chapterText(i);
            if (!text.endsWith(QLatin1Char('\n')))
                text += QLatin1Char('\n');
            if (i + 1 < doc.chapterCount())
                text += QLatin1Char('\n');
        }
        QString dest = targetPath;
        if (!dest.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive))
            dest += QStringLiteral(".txt");
        dest = uniquePath(dest, false);
        QSaveFile out(dest);
        if (!out.open(QIODevice::WriteOnly)) {
            r.message = QStringLiteral("默认导出失败：%1").arg(out.errorString());
            return r;
        }
        const QByteArray utf8 = text.toUtf8();
        if (out.write(utf8) != utf8.size() || !out.commit()) {
            r.message = QStringLiteral("默认导出失败：写入文件出错");
            return r;
        }
        r.ok = true;
        r.outputPath = dest;
        r.message = QStringLiteral("已默认导出为 UTF-8 文本：%1").arg(QDir::toNativeSeparators(dest));
        return r;
    }

    // 漫画默认导出：CBZ
    if (!QFileInfo::exists(file->path)) {
        r.message = QStringLiteral("原始文件丢失（原位置：%1）").arg(QDir::toNativeSeparators(file->path));
        return r;
    }
    QList<QPair<QString, QByteArray>> pages;
    QString error;
    if (!collectComicPages(*file, QStringLiteral("auto"), &pages, &error)) {
        r.message = QStringLiteral("默认导出失败：%1").arg(error);
        return r;
    }
    QString dest = targetPath;
    if (!dest.endsWith(QLatin1String(".cbz"), Qt::CaseInsensitive))
        dest += QStringLiteral(".cbz");
    dest = uniquePath(dest, false);
    if (!writeStoredZip(dest, pages, &error)) {
        r.message = QStringLiteral("默认导出失败：%1").arg(error);
        return r;
    }
    r.ok = true;
    r.outputPath = dest;
    r.message = QStringLiteral("已默认导出 CBZ 漫画包（共 %1 页）：%2").arg(pages.size()).arg(QDir::toNativeSeparators(dest));
    return r;
}
