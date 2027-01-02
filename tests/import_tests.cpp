#include <QtTest>

#include <QBuffer>
#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <zlib.h>

#include <cstring>

#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/ReadingDao.h"
#include "import/MetadataTools.h"
#include "import/ArchiveExtract.h"
#include "import/ImportFolderAnalyzer.h"
#include "import/ImportQueue.h"
#include "import/ImportService.h"
#include "import/ZipArchive.h"
#include "import/ExportService.h"
#include "reading/ComicDocument.h"
#include "reading/ComicSeries.h"

#include <QProcess>

namespace {

void appendU16(QByteArray &out, quint16 v)
{
    out.append(char(v & 0xff));
    out.append(char((v >> 8) & 0xff));
}

void appendU32(QByteArray &out, quint32 v)
{
    out.append(char(v & 0xff));
    out.append(char((v >> 8) & 0xff));
    out.append(char((v >> 16) & 0xff));
    out.append(char((v >> 24) & 0xff));
}

QByteArray makePng(const QColor &color, const QSize &size = QSize(80, 120))
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(bytes) == bytes.size();
}

QByteArray rawDeflate(const QByteArray &input)
{
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return QByteArray();

    QByteArray out;
    out.resize(int(deflateBound(&zs, uLong(input.size()))));
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.constData()));
    zs.avail_in = uInt(input.size());
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = uInt(out.size());
    const int ret = deflate(&zs, Z_FINISH);
    const uLong produced = zs.total_out;
    deflateEnd(&zs);
    if (ret != Z_STREAM_END)
        return QByteArray();
    out.resize(int(produced));
    return out;
}

struct ZipSpec
{
    QByteArray rawName;
    QByteArray data;
    bool deflate = false;
    quint16 flags = 0x0800;   // 默认 UTF-8 文件名
};

/** 测试用最小 ZIP 生成器：stored(0) / deflate(8)，可指定原始文件名字节和 flags */
QByteArray buildZip(const QList<ZipSpec> &specs)
{
    QByteArray out;
    struct Central
    {
        QByteArray rawName;
        quint16 flags = 0;
        quint16 method = 0;
        quint32 crc = 0;
        quint32 compSize = 0;
        quint32 uncompSize = 0;
        quint32 offset = 0;
    };
    QList<Central> central;

    for (const ZipSpec &spec : specs) {
        const quint16 method = spec.deflate ? 8 : 0;
        const QByteArray payload = spec.deflate ? rawDeflate(spec.data) : spec.data;
        const quint32 crc = crc32(0L, reinterpret_cast<const Bytef *>(spec.data.constData()), uInt(spec.data.size()));
        const quint32 offset = quint32(out.size());

        appendU32(out, 0x04034b50u);
        appendU16(out, 20);
        appendU16(out, spec.flags);
        appendU16(out, method);
        appendU16(out, 0);
        appendU16(out, 0);
        appendU32(out, crc);
        appendU32(out, quint32(payload.size()));
        appendU32(out, quint32(spec.data.size()));
        appendU16(out, quint16(spec.rawName.size()));
        appendU16(out, 0);
        out.append(spec.rawName);
        out.append(payload);

        Central c;
        c.rawName = spec.rawName;
        c.flags = spec.flags;
        c.method = method;
        c.crc = crc;
        c.compSize = quint32(payload.size());
        c.uncompSize = quint32(spec.data.size());
        c.offset = offset;
        central.append(c);
    }

    const quint32 cdOffset = quint32(out.size());
    for (const Central &c : central) {
        appendU32(out, 0x02014b50u);
        appendU16(out, 20);
        appendU16(out, 20);
        appendU16(out, c.flags);
        appendU16(out, c.method);
        appendU16(out, 0);
        appendU16(out, 0);
        appendU32(out, c.crc);
        appendU32(out, c.compSize);
        appendU32(out, c.uncompSize);
        appendU16(out, quint16(c.rawName.size()));
        appendU16(out, 0);
        appendU16(out, 0);
        appendU16(out, 0);
        appendU16(out, 0);
        appendU32(out, 0);
        appendU32(out, c.offset);
        out.append(c.rawName);
    }
    const quint32 cdSize = quint32(out.size()) - cdOffset;

    appendU32(out, 0x06054b50u);
    appendU16(out, 0);
    appendU16(out, 0);
    appendU16(out, quint16(central.size()));
    appendU16(out, quint16(central.size()));
    appendU32(out, cdSize);
    appendU32(out, cdOffset);
    appendU16(out, 0);
    return out;
}

int bookCount(Database &db)
{
    return BookDao(db).count();
}

} // namespace

class ImportTests : public QObject
{
    Q_OBJECT

private slots:
    void importFolderCopyAndDuplicate();
    void importCoverRules();
    void metadataToolsAndImportAutofill();
    void importZipDeflateAndDuplicate();
    void importZipGbkFilename();
    void importMoveAndLinkRules();
    void sourceRelinkMissingAndMoved();
    void badFilesAreIsolated();
    void importNestedZip();
    void import7zArchive();
    void importRarArchive();
    void quarantineLogRecordsFailures();
    void backgroundQueueReportsProgress();
    void exportDirectAndDefault();
    void episodesAddReadAndDetach();
    void folderImportAnalysisAndEpisodeBundle();
    void realSamplesCorpus();
};

void ImportTests::importFolderCopyAndDuplicate()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString srcDir = tmp.filePath(QStringLiteral("src/MyFolderComic"));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p10.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p1.png"), makePng(Qt::blue)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/sub/p3.png"), makePng(Qt::yellow)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/notes.txt"), QByteArray("not a page")));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/__MACOSX/._p0.png"), makePng(Qt::gray)));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));

    ImportService service(db, root);
    const ImportSummary summary = service.importPaths({ srcDir });
    QCOMPARE(summary.results.size(), 1);
    const ImportResult first = summary.results.first();
    QVERIFY2(first.status == ImportStatus::Imported, qPrintable(first.message));
    QCOMPARE(first.title, QStringLiteral("MyFolderComic"));
    QCOMPARE(first.pageCount, 4);   // p1 / p2 / sub/p3 / p10，忽略 txt 和 __MACOSX
    QVERIFY(first.bookId > 0);
    QVERIFY(QFileInfo::exists(first.coverPath));
    QVERIFY(QImage(first.coverPath).width() <= 640);

    const std::optional<Book> book = BookDao(db).findById(first.bookId);
    QVERIFY(book.has_value());
    QCOMPARE(book->type, BookType::Comic);
    QCOMPARE(book->title, QStringLiteral("MyFolderComic"));
    QCOMPARE(book->coverPath, first.coverPath);

    const QList<BookFile> files = FileDao(db).listByBook(first.bookId);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().kind, FileKind::Folder);
    QCOMPARE(files.first().md5.size(), 32);
    QVERIFY(QDir::cleanPath(files.first().path).startsWith(QDir::cleanPath(root) + QStringLiteral("/files/")));
    QVERIFY(QDir(files.first().path).exists());
    QVERIFY(QFileInfo::exists(files.first().path + QStringLiteral("/p1.png")));
    // copy 规则：原始目录保持不动
    QVERIFY(QFileInfo::exists(srcDir + QStringLiteral("/p1.png")));

    const QList<Chapter> chapters = ChapterDao(db).listByBook(first.bookId);
    QCOMPARE(chapters.size(), 1);
    QCOMPARE(chapters.first().title, QStringLiteral("全一话"));
    QCOMPARE(chapters.first().wordCount, 4);
    QCOMPARE(bookCount(db), 1);

    // 同一路径再导一次 -> Duplicate
    const ImportResult again = service.importOne(srcDir);
    QCOMPARE(again.status, ImportStatus::Duplicate);
    QCOMPARE(again.bookId, first.bookId);
    QCOMPARE(bookCount(db), 1);

    // 同样内容换个文件夹名 / 路径：文件夹指纹相同，仍应判重
    const QString copyDir = tmp.filePath(QStringLiteral("src/RenamedFolder"));
    QVERIFY(writeBytes(copyDir + QStringLiteral("/p10.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(copyDir + QStringLiteral("/p2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(copyDir + QStringLiteral("/p1.png"), makePng(Qt::blue)));
    QVERIFY(writeBytes(copyDir + QStringLiteral("/sub/p3.png"), makePng(Qt::yellow)));
    const ImportResult copied = service.importOne(copyDir);
    QCOMPARE(copied.status, ImportStatus::Duplicate);
    QCOMPARE(copied.bookId, first.bookId);
    QCOMPARE(bookCount(db), 1);
}

void ImportTests::importCoverRules()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString srcDir = tmp.filePath(QStringLiteral("src/CoverRuleComic"));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p1.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p3.png"), makePng(Qt::blue)));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());

    // 指定位置：取第 2 张（绿色）
    ImportOptions indexOpt;
    indexOpt.coverRule = QStringLiteral("index");
    indexOpt.coverIndex = 2;
    ImportService indexService(db, root, indexOpt);
    const ImportResult indexed = indexService.importOne(srcDir);
    QVERIFY2(indexed.status == ImportStatus::Imported, qPrintable(indexed.message));
    QVERIFY(QFileInfo::exists(indexed.coverPath));
    const QColor indexedColor = QImage(indexed.coverPath).pixelColor(10, 10);
    QVERIFY(indexedColor.green() > indexedColor.red() && indexedColor.green() > indexedColor.blue());

    // 指定位置超出页数：夹到最后一页（蓝色）
    const QString srcDir2 = tmp.filePath(QStringLiteral("src/CoverRuleComic2"));
    QVERIFY(writeBytes(srcDir2 + QStringLiteral("/a1.png"), makePng(Qt::yellow)));
    QVERIFY(writeBytes(srcDir2 + QStringLiteral("/a2.png"), makePng(Qt::blue)));
    ImportOptions overOpt;
    overOpt.coverRule = QStringLiteral("index");
    overOpt.coverIndex = 99;
    ImportService overService(db, root, overOpt);
    const ImportResult over = overService.importOne(srcDir2);
    QVERIFY2(over.status == ImportStatus::Imported, qPrintable(over.message));
    const QColor overColor = QImage(over.coverPath).pixelColor(10, 10);
    QVERIFY(overColor.blue() > overColor.red() && overColor.blue() > overColor.green());

    // 仅手动：不自动生成封面
    const QString srcDir3 = tmp.filePath(QStringLiteral("src/CoverRuleManual"));
    QVERIFY(writeBytes(srcDir3 + QStringLiteral("/m1.png"), makePng(Qt::cyan)));
    ImportOptions manualOpt;
    manualOpt.coverRule = QStringLiteral("manual");
    ImportService manualService(db, root, manualOpt);
    const ImportResult manual = manualService.importOne(srcDir3);
    QVERIFY2(manual.status == ImportStatus::Imported, qPrintable(manual.message));
    QVERIFY(manual.coverPath.isEmpty());
    const std::optional<Book> manualBook = BookDao(db).findById(manual.bookId);
    QVERIFY(manualBook.has_value());
    QVERIFY(manualBook->coverPath.isEmpty());
}

void ImportTests::metadataToolsAndImportAutofill()
{
#ifdef Q_OS_WIN
    // 简繁转换：Windows 系统映射（双向可逆）
    QCOMPARE(MetadataTools::toTraditional(QStringLiteral("海贼王 进击的巨人")),
             QStringLiteral("海賊王 進擊的巨人"));
    QCOMPARE(MetadataTools::toSimplified(QStringLiteral("海賊王 進擊的巨人")),
             QStringLiteral("海贼王 进击的巨人"));
#endif

    // 原始文件名提取（简介页改回 / 补全用）
    QCOMPARE(MetadataTools::rawStemFromPath(QStringLiteral("C:/lib/files/abc/[谏山创] 进击的巨人 (2013).cbz")),
             QStringLiteral("[谏山创] 进击的巨人 (2013)"));
    QCOMPARE(MetadataTools::rawStemFromPath(QStringLiteral("C:/lib/files/abc/[谏山创] 进击的巨人 (2013)"), true),
             QStringLiteral("[谏山创] 进击的巨人 (2013)"));
    QCOMPARE(MetadataTools::rawStemFromPath(QStringLiteral("C:/lib/files/abc/某小说 [作者：张三].txt")),
             QStringLiteral("某小说 [作者：张三]"));

    // 文件名解析
    {
        const MetadataTools::FilenameInfo a = MetadataTools::parseFilenameStem(
            QStringLiteral("[谏山创] 进击的巨人 (2013)"));
        QCOMPARE(a.title, QStringLiteral("进击的巨人"));
        QCOMPARE(a.author, QStringLiteral("谏山创"));
        QCOMPARE(a.publishedOn, QStringLiteral("2013"));
    }
    {
        const MetadataTools::FilenameInfo b = MetadataTools::parseFilenameStem(
            QStringLiteral("进击的巨人 - 谏山创"));
        QCOMPARE(b.title, QStringLiteral("进击的巨人"));
        QCOMPARE(b.author, QStringLiteral("谏山创"));
        QVERIFY(b.publishedOn.isEmpty());
    }
    {
        const MetadataTools::FilenameInfo c = MetadataTools::parseFilenameStem(
            QStringLiteral("【作者：尾田荣一郎】海贼王 [完结]"));
        QCOMPARE(c.title, QStringLiteral("海贼王"));
        QCOMPARE(c.author, QStringLiteral("尾田荣一郎"));
    }
    {
        const MetadataTools::FilenameInfo d = MetadataTools::parseFilenameStem(
            QStringLiteral("海贼王 (1997) v01"));
        QCOMPARE(d.title, QStringLiteral("海贼王"));
        QCOMPARE(d.publishedOn, QStringLiteral("1997"));
    }
    {
        const MetadataTools::FilenameInfo e = MetadataTools::parseFilenameStem(QStringLiteral("MyCbz"));
        QCOMPARE(e.title, QStringLiteral("MyCbz"));
        QVERIFY(e.author.isEmpty());
        QVERIFY(e.publishedOn.isEmpty());
    }

    // 导入时自动补全（默认开启）：标题 / 作者 / 年份写入 Book
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString archivePath = tmp.filePath(QStringLiteral("src/[谏山创] 进击的巨人 (2013).cbz"));
    const QByteArray zip = buildZip({
        { QByteArray("1.png"), makePng(Qt::red), true },
        { QByteArray("2.png"), makePng(Qt::blue), true },
    });
    QVERIFY(writeBytes(archivePath, zip));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());
    ImportService autoService(db, root);
    const ImportResult autoRes = autoService.importOne(archivePath);
    QVERIFY2(autoRes.status == ImportStatus::Imported, qPrintable(autoRes.message));
    QCOMPARE(autoRes.title, QStringLiteral("进击的巨人"));
    {
        const std::optional<Book> book = BookDao(db).findById(autoRes.bookId);
        QVERIFY(book.has_value());
        QCOMPARE(book->title, QStringLiteral("进击的巨人"));
        QCOMPARE(book->author, QStringLiteral("谏山创"));
        QCOMPARE(book->publishedOn, QStringLiteral("2013"));
    }

    // 关闭自动补全：标题保持原始文件名，不写作者 / 年份
    const QString archivePath2 = tmp.filePath(QStringLiteral("src/[谏山创] 进击的巨人 (2013) 副本.cbz"));
    const QByteArray zip2 = buildZip({
        { QByteArray("1.png"), makePng(Qt::red), true },
        { QByteArray("2.png"), makePng(Qt::blue), true },
        { QByteArray("3.png"), makePng(Qt::green), true },
    });
    QVERIFY(writeBytes(archivePath2, zip2));
    ImportOptions rawOpt;
    rawOpt.autoMetadata = false;
    ImportService rawService(db, root, rawOpt);
    const ImportResult rawRes = rawService.importOne(archivePath2);
    QVERIFY2(rawRes.status == ImportStatus::Imported, qPrintable(rawRes.message));
    QCOMPARE(rawRes.title, QStringLiteral("[谏山创] 进击的巨人 (2013) 副本"));
    const std::optional<Book> rawBook = BookDao(db).findById(rawRes.bookId);
    QVERIFY(rawBook.has_value());
    QVERIFY(rawBook->author.isEmpty());
    QVERIFY(rawBook->publishedOn.isEmpty());
}

void ImportTests::importZipDeflateAndDuplicate()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString archivePath = tmp.filePath(QStringLiteral("src/MyCbz.cbz"));
    const QByteArray zip = buildZip({
        { QByteArray("pages/10.png"), makePng(Qt::red), true },
        { QByteArray("pages/2.png"), makePng(Qt::green), true },
        { QByteArray("pages/1.png"), makePng(Qt::blue), true },
        { QByteArray("readme.txt"), QByteArray("ignore me"), true },
        { QByteArray("__MACOSX/._1.png"), makePng(Qt::gray), true },
    });
    QVERIFY(writeBytes(archivePath, zip));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());
    ImportService service(db, root);

    const ImportResult r = service.importOne(archivePath);
    QVERIFY2(r.status == ImportStatus::Imported, qPrintable(r.message));
    QCOMPARE(r.title, QStringLiteral("MyCbz"));
    QCOMPARE(r.pageCount, 3);
    QVERIFY(QFileInfo::exists(r.coverPath));

    const QList<BookFile> files = FileDao(db).listByBook(r.bookId);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().kind, FileKind::Cbz);
    QVERIFY(QFileInfo::exists(files.first().path));
    QVERIFY(files.first().path.endsWith(QStringLiteral("/MyCbz.cbz")));
    QVERIFY(QFileInfo::exists(archivePath));   // copy 规则，源文件保留

    // 同字节换个文件名 -> 仍然按 MD5 判重
    const QString renamed = tmp.filePath(QStringLiteral("src/RenamedCopy.cbz"));
    QVERIFY(writeBytes(renamed, zip));
    const ImportResult dup = service.importOne(renamed);
    QCOMPARE(dup.status, ImportStatus::Duplicate);
    QCOMPARE(dup.bookId, r.bookId);
    QCOMPARE(bookCount(db), 1);
    QCOMPARE(FileDao(db).listByBook(r.bookId).size(), 1);
}

void ImportTests::importZipGbkFilename()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString archivePath = tmp.filePath(QStringLiteral("src/GbkZip.zip"));

    // GBK 编码的“漫画.png” + 不设 UTF-8 标志位（flags=0）；另一个 ASCII 文件名
    const QByteArray gbkName = QByteArray::fromHex("c2febbad") + QByteArray(".png");
    const QByteArray zip = buildZip({
        { gbkName, makePng(Qt::red), false, 0 },
        { QByteArray("p2.png"), makePng(Qt::blue), false, 0x0800 },
    });
    QVERIFY(writeBytes(archivePath, zip));

    ZipArchive reader;
    QString error;
    QVERIFY2(reader.open(archivePath, QStringLiteral("auto"), &error), qPrintable(error));
    const QList<ZipArchive::Entry> entries = reader.entries();
    bool foundGbkName = false;
    for (const ZipArchive::Entry &e : entries) {
        if (e.name == QStringLiteral("漫画.png"))
            foundGbkName = true;
        if (e.name == QStringLiteral("漫画.png")) {
            QString readError;
            const QByteArray bytes = reader.read(e, 1024 * 1024, &readError);
            QVERIFY2(!bytes.isEmpty(), qPrintable(readError));
        }
    }
    QVERIFY(foundGbkName);

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());
    ImportService service(db, root);
    const ImportResult r = service.importOne(archivePath);
    QVERIFY2(r.status == ImportStatus::Imported, qPrintable(r.message));
    QCOMPARE(r.title, QStringLiteral("GbkZip"));
    QCOMPARE(r.pageCount, 2);
    const QList<BookFile> files = FileDao(db).listByBook(r.bookId);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().kind, FileKind::Zip);
}

void ImportTests::importMoveAndLinkRules()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());

    // move：源压缩包被移入 files/，原位置消失
    const QString moveSrc = tmp.filePath(QStringLiteral("src/MoveMe.cbz"));
    QVERIFY(writeBytes(moveSrc, buildZip({ { QByteArray("1.png"), makePng(Qt::red), true } })));
    ImportOptions moveOpt;
    moveOpt.fileTransferRule = QStringLiteral("move");
    ImportService moveService(db, root, moveOpt);
    const ImportResult moved = moveService.importOne(moveSrc);
    QVERIFY2(moved.status == ImportStatus::Imported, qPrintable(moved.message));
    QVERIFY(!QFileInfo::exists(moveSrc));
    const QList<BookFile> movedFiles = FileDao(db).listByBook(moved.bookId);
    QCOMPARE(movedFiles.size(), 1);
    QVERIFY(QFileInfo::exists(movedFiles.first().path));
    QVERIFY(movedFiles.first().path.endsWith(QStringLiteral("/MoveMe.cbz")));

    // link：不复制不移动，数据库里记录原始路径
    const QString linkDir = tmp.filePath(QStringLiteral("src/LinkFolder"));
    QVERIFY(writeBytes(linkDir + QStringLiteral("/1.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(linkDir + QStringLiteral("/2.png"), makePng(Qt::blue)));
    ImportOptions linkOpt;
    linkOpt.fileTransferRule = QStringLiteral("link");
    ImportService linkService(db, root, linkOpt);
    const ImportResult linked = linkService.importOne(linkDir);
    QVERIFY2(linked.status == ImportStatus::Imported, qPrintable(linked.message));
    QVERIFY(QDir(linkDir).exists());
    const QList<BookFile> linkedFiles = FileDao(db).listByBook(linked.bookId);
    QCOMPARE(linkedFiles.size(), 1);
    QCOMPARE(linkedFiles.first().path, QDir::cleanPath(QFileInfo(linkDir).absoluteFilePath()));
    QVERIFY(!QFileInfo::exists(root + QStringLiteral("/files/") + linkedFiles.first().md5));
}

void ImportTests::sourceRelinkMissingAndMoved()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());
    ImportOptions linkOpt;
    linkOpt.fileTransferRule = QStringLiteral("link");
    ImportService service(db, root, linkOpt);

    // ---- 漫画文件夹（link 模式）：模拟移动硬盘拔出 → 原位置放回不同内容 → 移动到新位置 ----
    const QString srcDir = tmp.filePath(QStringLiteral("src/ComicA"));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/1.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/2.png"), makePng(Qt::green)));
    const ImportResult imported = service.importOne(srcDir);
    QVERIFY2(imported.status == ImportStatus::Imported, qPrintable(imported.message));
    const qint64 comicId = imported.bookId;
    const QList<BookFile> files0 = FileDao(db).listByBook(comicId);
    QCOMPARE(files0.size(), 1);
    const qint64 comicFileId = files0.first().id;
    const QString oldMd5 = files0.first().md5;

    // 元数据与进度：重新关联后都必须保留（此时标题仍是 ComicA，和文件名对得上）
    Book book = *BookDao(db).findById(comicId);
    book.author = QStringLiteral("作者甲");
    book.favoriteLevel = 4;
    QVERIFY(BookDao(db).update(book));
    ReadingProgress prog;
    prog.bookId = comicId;
    prog.fileId = comicFileId;
    prog.pageIndex = 1;
    prog.pageCount = 2;
    prog.percent = 50.0;
    QVERIFY(ReadingDao(db).saveProgress(prog));

    // 1) 文件不见了（移动硬盘未接入）
    QVERIFY(QDir(srcDir).removeRecursively());
    SourceRelinkResult r = service.refreshBookSource(comicId);
    QVERIFY(!r.ok);
    QVERIFY(r.missing);
    QCOMPARE(FileDao(db).listByBook(comicId).first().status, FileStatus::Missing);

    // 2) 同一位置重新放入，但内容不同（多了一页 + 第一页换了颜色）：重新检测应能对接并刷新页数 / MD5
    QVERIFY(writeBytes(srcDir + QStringLiteral("/1.png"), makePng(Qt::blue, QSize(100, 150))));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/3.png"), makePng(Qt::yellow)));
    r = service.refreshBookSource(comicId, comicFileId);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.missing == false);
    QVERIFY(r.changed);
    QVERIFY(r.mismatch);                    // 页数 2 → 3 与记录对不上：只标记，不拦截
    QCOMPARE(r.mismatchLevel, 1);           // 元数据不符（可忽略）
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("页数")));
    QCOMPARE(r.unitCount, 3);
    const BookFile refreshed = FileDao(db).listByBook(comicId).first();
    QCOMPARE(refreshed.status, FileStatus::Ok);
    QVERIFY(refreshed.md5 != oldMd5);
    QVERIFY(refreshed.fileSize > 0);
    QCOMPARE(ChapterDao(db).listByBook(comicId).first().wordCount, 3);
    const Book afterRefresh = *BookDao(db).findById(comicId);
    QCOMPARE(afterRefresh.title, QStringLiteral("ComicA"));
    QCOMPARE(afterRefresh.author, QStringLiteral("作者甲"));
    QCOMPARE(afterRefresh.favoriteLevel, 4);
    QCOMPARE(afterRefresh.sourceMismatch, 1);
    const ReadingProgress progAfterRefresh = *ReadingDao(db).progressFor(comicId);
    QCOMPARE(progAfterRefresh.pageCount, 3);
    QCOMPARE(progAfterRefresh.pageIndex, 1);
    // 轻微不符可被用户忽略：清除标记，文件记录与进度保持不变
    r = service.ignoreMismatchedSource(comicId);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!r.mismatch);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 0);
    QVERIFY(BookDao(db).findById(comicId)->sourceMismatchDetail.isEmpty());
    QCOMPARE(FileDao(db).listByBook(comicId).first().md5, refreshed.md5);

    // 元数据被用户手动改名后，把移动后的文件夹也改成对应书名，重新关联仍应通过
    Book renamedBook = *BookDao(db).findById(comicId);
    renamedBook.title = QStringLiteral("我手动改过的书名");
    QVERIFY(BookDao(db).update(renamedBook));

    // 3) 改错类型：给漫画文件夹选一个 txt 文件 -> 拒绝且不改记录
    const QString wrongPath = tmp.filePath(QStringLiteral("src/not_folder.txt"));
    QVERIFY(writeBytes(wrongPath, QByteArray("hello")));
    r = service.relocateBookSource(comicId, comicFileId, wrongPath);
    QVERIFY(!r.ok);
    QVERIFY(!r.error.isEmpty());
    QCOMPARE(FileDao(db).listByBook(comicId).first().path, refreshed.path);

    // 4) 文件夹移动了位置并改了名（改成和元数据一致的标题），且只剩 1 页：更改存储位置应把记录指向新位置并把进度夹回有效范围
    const QString movedDir = tmp.filePath(QStringLiteral("moved/我手动改过的书名"));
    QVERIFY(writeBytes(movedDir + QStringLiteral("/only.png"), makePng(Qt::magenta)));
    QVERIFY(QDir(srcDir).removeRecursively());
    r = service.relocateBookSource(comicId, comicFileId, movedDir);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.mismatch);
    QCOMPARE(r.mismatchLevel, 1);           // 标题对得上，但页数 3 → 1：可忽略的元数据不符
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("页数")));
    QVERIFY(r.relocated);
    QVERIFY(r.changed);
    QCOMPARE(r.unitCount, 1);
    const BookFile relocated = FileDao(db).listByBook(comicId).first();
    QCOMPARE(relocated.path, QDir::cleanPath(QFileInfo(movedDir).absoluteFilePath()));
    QCOMPARE(relocated.status, FileStatus::Ok);
    QCOMPARE(ChapterDao(db).listByBook(comicId).first().wordCount, 1);
    const ReadingProgress progAfterMove = *ReadingDao(db).progressFor(comicId);
    QCOMPARE(progAfterMove.pageCount, 1);
    QCOMPARE(progAfterMove.pageIndex, 0);
    QCOMPARE(BookDao(db).findById(comicId)->title, QStringLiteral("我手动改过的书名"));
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 1);
    QVERIFY(service.ignoreMismatchedSource(comicId).ok);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 0);

    // 4.5) 放错文件（文件名标题与书名对不上）：照常关联但标记为「书名不符」，严重标不可忽略
    const QString wrongDir = tmp.filePath(QStringLiteral("wrong/完全无关的另一本书"));
    QVERIFY(writeBytes(wrongDir + QStringLiteral("/1.png"), makePng(Qt::gray, QSize(64, 96))));
    r = service.relocateBookSource(comicId, comicFileId, wrongDir);
    QVERIFY2(r.ok, qPrintable(r.error));    // 只标记，不拒绝关联
    QVERIFY(r.mismatch);
    QCOMPARE(r.mismatchLevel, 2);           // 书名不符（不可忽略）
    QCOMPARE(r.candidateTitle, QStringLiteral("完全无关的另一本书"));
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("不一致")));
    Book marked = *BookDao(db).findById(comicId);
    QCOMPARE(marked.sourceMismatch, 2);
    QCOMPARE(marked.sourceMismatchPath, QDir::cleanPath(QFileInfo(wrongDir).absoluteFilePath()));
    QCOMPARE(marked.sourceMismatchNote, QStringLiteral("完全无关的另一本书"));
    QVERIFY(!marked.sourceMismatchDetail.isEmpty());
    QCOMPARE(FileDao(db).listByBook(comicId).first().path, QDir::cleanPath(QFileInfo(wrongDir).absoluteFilePath()));
    QCOMPARE(ChapterDao(db).listByBook(comicId).first().wordCount, 1);
    // 书名不符属于严重标：不能忽略
    r = service.ignoreMismatchedSource(comicId);
    QVERIFY(!r.ok);
    QVERIFY(r.mismatch);
    QCOMPARE(r.mismatchLevel, 2);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 2);
    // 其他元数据编辑（如作者）不能把不符标记覆盖掉
    Book editedMarked = marked;
    editedMarked.author = QStringLiteral("作者乙");
    QVERIFY(BookDao(db).update(editedMarked));
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 2);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatchDetail, marked.sourceMismatchDetail);

    // 换回文件名与书名一致的文件夹：严重标解除（页数 1 → 1、内容不同不算元数据不符）
    const QString matchDir = tmp.filePath(QStringLiteral("match/我手动改过的书名"));
    QVERIFY(writeBytes(matchDir + QStringLiteral("/1.png"), makePng(Qt::darkGray, QSize(80, 120))));
    r = service.relocateBookSource(comicId, comicFileId, matchDir);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!r.mismatch);
    QCOMPARE(r.mismatchLevel, 0);
    Book cleared = *BookDao(db).findById(comicId);
    QCOMPARE(cleared.sourceMismatch, 0);
    QVERIFY(cleared.sourceMismatchPath.isEmpty());
    QCOMPARE(FileDao(db).listByBook(comicId).first().path, QDir::cleanPath(QFileInfo(matchDir).absoluteFilePath()));
    QCOMPARE(cleared.title, QStringLiteral("我手动改过的书名"));

    // 4.6) 同目录重新检测时内容变成 2 页、标题仍对得上：只标「元数据不符」，可忽略
    const QString matchDirMd5 = FileDao(db).listByBook(comicId).first().md5;
    QVERIFY(writeBytes(matchDir + QStringLiteral("/1.png"), makePng(Qt::cyan, QSize(80, 120))));
    QVERIFY(writeBytes(matchDir + QStringLiteral("/2.png"), makePng(Qt::magenta, QSize(80, 120))));
    r = service.refreshBookSource(comicId);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.mismatch);
    QCOMPARE(r.mismatchLevel, 1);
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("2 页")));
    QCOMPARE(r.unitCount, 2);
    QVERIFY(FileDao(db).listByBook(comicId).first().md5 != matchDirMd5);
    QCOMPARE(ChapterDao(db).listByBook(comicId).first().wordCount, 2);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 1);
    const QString twoPageMd5 = FileDao(db).listByBook(comicId).first().md5;
    // 忽略后标记清空，文件与页数保留
    QVERIFY(service.ignoreMismatchedSource(comicId).ok);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 0);
    QCOMPARE(FileDao(db).listByBook(comicId).first().md5, twoPageMd5);

    // 5) 同一份内容属于另一本书：不拒绝，仍关联并标「元数据不符」（可忽略）
    const QString otherDir = tmp.filePath(QStringLiteral("src/OtherBook"));
    QVERIFY(writeBytes(otherDir + QStringLiteral("/1.png"), makePng(Qt::blue, QSize(100, 150))));
    QVERIFY(writeBytes(otherDir + QStringLiteral("/2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(otherDir + QStringLiteral("/3.png"), makePng(Qt::yellow)));
    const ImportResult otherImport = service.importOne(otherDir);
    QVERIFY2(otherImport.status == ImportStatus::Imported, qPrintable(otherImport.message));
    // 复制同一内容（MD5 相同）到与本书书名一致的文件夹：页数 2 → 3 + 内容已属于《OtherBook》，都是可忽略的元数据不符
    const QString dupDir = tmp.filePath(QStringLiteral("dup/我手动改过的书名"));
    QVERIFY(writeBytes(dupDir + QStringLiteral("/1.png"), makePng(Qt::blue, QSize(100, 150))));
    QVERIFY(writeBytes(dupDir + QStringLiteral("/2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(dupDir + QStringLiteral("/3.png"), makePng(Qt::yellow)));
    r = service.relocateBookSource(comicId, comicFileId, dupDir);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.mismatch);
    QCOMPARE(r.mismatchLevel, 1);
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("同一文件内容已关联到《OtherBook》")));
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("页数")));
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 1);
    QCOMPARE(FileDao(db).listByBook(comicId).first().path, QDir::cleanPath(QFileInfo(dupDir).absoluteFilePath()));
    QVERIFY(service.ignoreMismatchedSource(comicId).ok);
    QCOMPARE(BookDao(db).findById(comicId)->sourceMismatch, 0);

    // ---- TXT 小说：同一位置内容变化（章节 2 → 3 → 1）也能继续对接 ----
    const QString txtPath = tmp.filePath(QStringLiteral("src/小说自定义标题.txt"));
    QVERIFY(writeBytes(txtPath, QByteArray("第一章 起点\r\n林深推开门。\r\n\r\n第二章 终点\r\n天亮了。\r\n")));
    const ImportResult novelImport = service.importOne(txtPath);
    QVERIFY2(novelImport.status == ImportStatus::Imported, qPrintable(novelImport.message));
    const qint64 novelId = novelImport.bookId;
    QCOMPARE(BookDao(db).findById(novelId)->title, QStringLiteral("小说自定义标题"));
    const QList<BookFile> novelFiles = FileDao(db).listByBook(novelId);
    ReadingProgress novelProg;
    novelProg.bookId = novelId;
    novelProg.fileId = novelFiles.first().id;
    novelProg.chapterIndex = 1;
    novelProg.position = 0.4;
    novelProg.percent = 60.0;
    QVERIFY(ReadingDao(db).saveProgress(novelProg));

    QVERIFY(writeBytes(txtPath, QByteArray(
            "第一章 起点\r\n林深推开门。\r\n\r\n第二章 中途\r\n雨落下来。\r\n\r\n第三章 终点\r\n天亮了。\r\n")));
    r = service.refreshBookSource(novelId);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.changed);
    QVERIFY(r.mismatch);                    // 章节数 2 → 3：标记为可忽略的元数据不符
    QCOMPARE(r.mismatchLevel, 1);
    QVERIFY(r.mismatchDetail.contains(QStringLiteral("章节数")));
    QCOMPARE(r.unitCount, 3);
    QCOMPARE(ChapterDao(db).listByBook(novelId).size(), 3);
    QCOMPARE(BookDao(db).findById(novelId)->title, QStringLiteral("小说自定义标题"));
    QCOMPARE(BookDao(db).findById(novelId)->sourceMismatch, 1);
    ReadingProgress novelAfter = *ReadingDao(db).progressFor(novelId);
    QCOMPARE(novelAfter.chapterIndex, 1);
    QCOMPARE(novelAfter.percent, 60.0);
    QCOMPARE(novelAfter.chapterId, qint64(0));
    QVERIFY(service.ignoreMismatchedSource(novelId).ok);
    QCOMPARE(BookDao(db).findById(novelId)->sourceMismatch, 0);

    // 缩成 1 章：阅读位置夹回第 0 章，不越界；章节数 3 → 1 再次标记但可忽略
    QVERIFY(writeBytes(txtPath, QByteArray("第一章 全篇\r\n新的结局。\r\n")));
    r = service.refreshBookSource(novelId);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.mismatch);
    QCOMPARE(r.mismatchLevel, 1);
    QCOMPARE(r.unitCount, 1);
    QCOMPARE(ChapterDao(db).listByBook(novelId).first().title, QStringLiteral("第一章 全篇"));
    novelAfter = *ReadingDao(db).progressFor(novelId);
    QCOMPARE(novelAfter.chapterIndex, 0);
    QCOMPARE(novelAfter.position, 0.4);
    QCOMPARE(BookDao(db).findById(novelId)->sourceMismatch, 1);
    QVERIFY(service.ignoreMismatchedSource(novelId).ok);
    QCOMPARE(BookDao(db).findById(novelId)->sourceMismatch, 0);
}

void ImportTests::badFilesAreIsolated()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));

    const QString badZip = tmp.filePath(QStringLiteral("src/bad.cbz"));
    QVERIFY(writeBytes(badZip, QByteArray("this is definitely not a zip file")));

    const QString goodZip = tmp.filePath(QStringLiteral("src/good.cbz"));
    const QByteArray goodBytes = buildZip({ { QByteArray("1.png"), makePng(Qt::red), true } });
    QVERIFY(writeBytes(goodZip, goodBytes));

    // 结构合法但第一页数据被破坏 -> CRC 校验失败，应隔离为 Failed
    const QByteArray name = QByteArray("1.png");
    QByteArray corrupt = buildZip({ { name, makePng(Qt::blue), false } });
    const int dataOffset = 30 + name.size();   // 本地文件头 + 文件名后就是 stored 数据
    corrupt[dataOffset] = char(corrupt.at(dataOffset) ^ 0xFF);
    const QString corruptZip = tmp.filePath(QStringLiteral("src/corrupt.cbz"));
    QVERIFY(writeBytes(corruptZip, corrupt));

    // 第 11 步起 TXT 小说已接入导入：两章样本
    const QString txt = tmp.filePath(QStringLiteral("src/novel.txt"));
    QVERIFY(writeBytes(txt, QByteArray("第一章 起点\r\n林深推开门。\r\n\r\n第二章 终点\r\n天亮了。\r\n")));
    const QString epub = tmp.filePath(QStringLiteral("src/novel.epub"));
    QVERIFY(writeBytes(epub, QByteArray("PK fake epub")));
    const QString missing = tmp.filePath(QStringLiteral("src/not_here.cbz"));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());

    ImportService service(db, root);
    int progressCalls = 0;
    int lastDone = 0;
    const ImportSummary summary = service.importPaths(
        { badZip, goodZip, corruptZip, txt, epub, missing },
        [&](int done, int total, const QString &) {
            ++progressCalls;
            QCOMPARE(total, 6);
            QCOMPARE(done, ++lastDone);
        });

    QCOMPARE(summary.results.size(), 6);
    QCOMPARE(summary.imported(), 2);     // good.cbz + novel.txt
    QCOMPARE(summary.failed(), 3);       // bad / corrupt / missing
    QCOMPARE(summary.unsupported(), 1);  // epub
    QCOMPARE(summary.duplicates(), 0);
    QCOMPARE(progressCalls, 6);
    QCOMPARE(bookCount(db), 2);

    // 坏文件不删不改，只是不进库；只有成功的那个生成了封面
    QVERIFY(QFileInfo::exists(badZip));
    QVERIFY(QFileInfo::exists(corruptZip));
    QCOMPARE(QDir(root + QStringLiteral("/covers")).entryList(QDir::Files).size(), 1);

    for (const ImportResult &r : summary.results) {
        if (r.sourcePath == goodZip) {
            QCOMPARE(r.status, ImportStatus::Imported);
        } else if (r.sourcePath == txt) {
            QCOMPARE(r.status, ImportStatus::Imported);
            QCOMPARE(r.pageCount, 2);      // 两章
            QVERIFY(r.bookId > 0);
        } else if (r.sourcePath == epub) {
            QCOMPARE(r.status, ImportStatus::Unsupported);
        } else {
            QCOMPARE(r.status, ImportStatus::Failed);
            QVERIFY(!r.message.isEmpty());
        }
    }
}

void ImportTests::importNestedZip()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());
    ImportService service(db, root);

    // 内层 CBZ：2 页
    const QByteArray inner = buildZip({
        { QByteArray("inner/1.png"), makePng(Qt::red), true },
        { QByteArray("inner/2.png"), makePng(Qt::green), true },
    });
    // 情况 A：外层 ZIP 同时有 1 张图 + 内层 CBZ
    const QString outerA = tmp.filePath(QStringLiteral("src/NestedA.zip"));
    QVERIFY(writeBytes(outerA, buildZip({
        { QByteArray("cover.png"), makePng(Qt::blue), true },
        { QByteArray("volume/inner.cbz"), inner, true },
    })));
    const ImportResult ra = service.importOne(outerA);
    QVERIFY2(ra.status == ImportStatus::Imported, qPrintable(ra.message));
    QCOMPARE(ra.title, QStringLiteral("NestedA"));
    QCOMPARE(ra.pageCount, 3);                     // 外层 1 页 + 内层 2 页
    QVERIFY(ra.message.contains(QStringLiteral("嵌套压缩包 1 个")));
    QVERIFY(QFileInfo::exists(outerA));            // copy 规则保留原压缩包
    const QList<BookFile> filesA = FileDao(db).listByBook(ra.bookId);
    QCOMPARE(filesA.size(), 1);
    QCOMPARE(filesA.first().kind, FileKind::Folder); // 解压后的页面按文件夹存
    QVERIFY(QDir(filesA.first().path).exists());

    // 情况 B：外层 ZIP 只有嵌套压缩包，没有自己的图片
    const QString outerB = tmp.filePath(QStringLiteral("src/NestedB.cbz"));
    QVERIFY(writeBytes(outerB, buildZip({
        { QByteArray("only_inner.zip"), inner, true },
    })));
    const ImportResult rb = service.importOne(outerB);
    QVERIFY2(rb.status == ImportStatus::Imported, qPrintable(rb.message));
    QCOMPARE(rb.title, QStringLiteral("NestedB"));
    QCOMPARE(rb.pageCount, 2);
    QCOMPARE(bookCount(db), 2);
}

void ImportTests::import7zArchive()
{
    const QString tool = ArchiveExtract::findExternalTool();
    if (tool.isEmpty() || !QFileInfo(tool).fileName().startsWith(QStringLiteral("7z"), Qt::CaseInsensitive))
        QSKIP("本机没有 7z，跳过 7Z 导入测试");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());

    // 用 7z 造一个真实的 .7z 样本（2 页）
    const QString srcDir = tmp.filePath(QStringLiteral("src/SevenPages"));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/1.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/2.png"), makePng(Qt::blue)));
    const QString archive = tmp.filePath(QStringLiteral("src/SevenPages.7z"));
    QProcess proc;
    proc.start(tool, { QStringLiteral("a"), QStringLiteral("-t7z"), archive, srcDir + QStringLiteral("/*") });
    QVERIFY(proc.waitForStarted(10000));
    QVERIFY(proc.waitForFinished(30000));
    QCOMPARE(proc.exitCode(), 0);
    QVERIFY(QFileInfo::exists(archive));

    ImportService service(db, root);
    const ImportResult r = service.importOne(archive);
    QVERIFY2(r.status == ImportStatus::Imported, qPrintable(r.message));
    QCOMPARE(r.title, QStringLiteral("SevenPages"));
    QCOMPARE(r.pageCount, 2);
    QVERIFY(QFileInfo::exists(r.coverPath));
    const QList<BookFile> files = FileDao(db).listByBook(r.bookId);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().kind, FileKind::Folder);
    QVERIFY(QFileInfo::exists(archive));   // copy 规则保留原 7z
    QCOMPARE(bookCount(db), 1);
}

void ImportTests::importRarArchive()
{
    // 用本机 Rar.exe 造一个真实 .rar（测系统 tar / 7-Zip / UnRAR 解压链路）；没有 Rar.exe 就跳过造样本
    const QString rarExe = QStandardPaths::findExecutable(QStringLiteral("Rar"));
    if (rarExe.isEmpty())
        QSKIP("本机没有 Rar.exe，跳过 RAR 导入测试");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());

    const QString srcDir = tmp.filePath(QStringLiteral("src/RarPages"));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/第一页.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/第2页.png"), makePng(Qt::blue)));
    const QString archive = tmp.filePath(QStringLiteral("src/RarPages.rar"));
    QProcess proc;
    proc.start(rarExe, { QStringLiteral("a"), QStringLiteral("-r"),
                         QDir::toNativeSeparators(archive),
                         QDir::toNativeSeparators(srcDir) + QStringLiteral("/*") });
    QVERIFY(proc.waitForStarted(10000));
    QVERIFY(proc.waitForFinished(30000));
    if (proc.exitCode() != 0 || !QFileInfo::exists(archive))
        QSKIP("本机 Rar.exe 不能命令行创建压缩包，跳过 RAR 导入测试");

    ImportService service(db, root);
    const ImportResult r = service.importOne(archive);
    QVERIFY2(r.status == ImportStatus::Imported, qPrintable(r.message));
    QCOMPARE(r.title, QStringLiteral("RarPages"));
    QCOMPARE(r.pageCount, 2);
    QVERIFY(QFileInfo::exists(r.coverPath));
    const QList<BookFile> files = FileDao(db).listByBook(r.bookId);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().kind, FileKind::Folder);
    QVERIFY(QFileInfo::exists(archive));   // copy 规则保留原 rar
}

void ImportTests::quarantineLogRecordsFailures()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QVERIFY(db.open());

    const QString badZip = tmp.filePath(QStringLiteral("src/BrokenPack.cbz"));
    QVERIFY(writeBytes(badZip, QByteArray("not a zip at all")));
    const QString missing = tmp.filePath(QStringLiteral("src/NotHere.zip"));

    ImportService service(db, root);
    const ImportResult bad = service.importOne(badZip);
    QCOMPARE(bad.status, ImportStatus::Failed);
    QCOMPARE(service.importOne(missing).status, ImportStatus::Failed);

    const QString logPath = root + QStringLiteral("/quarantine/import_failures.log");
    QVERIFY(QFileInfo::exists(logPath));
    QFile log(logPath);
    QVERIFY(log.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString text = QString::fromUtf8(log.readAll());
    QVERIFY2(text.contains(QStringLiteral("BrokenPack.cbz")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("NotHere.zip")), qPrintable(text));
    QCOMPARE(text.count(QLatin1Char('\n')), 2);
    // 损坏文件不被删除 / 改名
    QVERIFY(QFileInfo::exists(badZip));
}

void ImportTests::backgroundQueueReportsProgress()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString dbPath = tmp.filePath(QStringLiteral("library/mojuan.db"));
    Database db(dbPath);
    QVERIFY(db.open());

    const QString a = tmp.filePath(QStringLiteral("src/QueueA.cbz"));
    const QString b = tmp.filePath(QStringLiteral("src/QueueB.cbz"));
    QVERIFY(writeBytes(a, buildZip({ { QByteArray("1.png"), makePng(Qt::red), true } })));
    QVERIFY(writeBytes(b, buildZip({ { QByteArray("1.png"), makePng(Qt::blue), true } })));

    ImportQueue queue(dbPath, root);
    QSignalSpy progressSpy(&queue, &ImportQueue::progress);
    QSignalSpy batchSpy(&queue, &ImportQueue::batchFinished);
    QSignalSpy idleSpy(&queue, &ImportQueue::queueIdle);

    queue.enqueue({ a, b });
    QTRY_VERIFY_WITH_TIMEOUT(idleSpy.count() >= 1, 15000);
    QCOMPARE(batchSpy.count(), 1);
    QCOMPARE(progressSpy.count(), 2);
    QVERIFY(!queue.isBusy());
    QCOMPARE(queue.pendingCount(), 0);

    const ImportSummary summary = batchSpy.at(0).at(0).value<ImportSummary>();
    QCOMPARE(summary.imported(), 2);
    QCOMPARE(bookCount(db), 2);
}

void ImportTests::exportDirectAndDefault()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString srcDir = tmp.filePath(QStringLiteral("src/ExportComic"));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p10.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(srcDir + QStringLiteral("/p1.png"), makePng(Qt::blue)));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));
    ImportService service(db, root);
    const ImportResult imported = service.importOne(srcDir);
    QVERIFY2(imported.status == ImportStatus::Imported, qPrintable(imported.message));

    const std::optional<Book> book = BookDao(db).findById(imported.bookId);
    QVERIFY(book.has_value());
    const QList<BookFile> files = FileDao(db).listByBook(imported.bookId);
    QCOMPARE(files.size(), 1);

    const QString outDir = tmp.filePath(QStringLiteral("out"));
    QVERIFY(QDir().mkpath(outDir));
    ExportService exp;

    // 直接导出：原文件夹原样复制
    const ExportService::Result direct = exp.exportBook(*book, files, ExportService::Mode::Direct, outDir);
    QVERIFY2(direct.ok, qPrintable(direct.message));
    QVERIFY(QFileInfo::exists(direct.outputPath + QStringLiteral("/p1.png")));
    QVERIFY(QFileInfo::exists(direct.outputPath + QStringLiteral("/p10.png")));

    // 默认导出：CBZ，按页序 0001..0003
    const ExportService::Result def = exp.exportBook(*book, files, ExportService::Mode::Default,
                                                     outDir + QStringLiteral("/pack.cbz"));
    QVERIFY2(def.ok, qPrintable(def.message));
    QVERIFY(QFileInfo::exists(def.outputPath));
    ZipArchive zip;
    QVERIFY2(zip.open(def.outputPath, QStringLiteral("auto"), &error), qPrintable(error));
    const QList<ZipArchive::Entry> entries = zip.imageEntries();
    QCOMPARE(entries.size(), 3);
    QCOMPARE(entries.at(0).name, QStringLiteral("0001.png"));
    QCOMPARE(entries.at(2).name, QStringLiteral("0003.png"));
    for (const ZipArchive::Entry &e : entries) {
        QString rerr;
        const QByteArray bytes = zip.read(e, 16 * 1024 * 1024, &rerr);
        QVERIFY2(!bytes.isEmpty(), qPrintable(rerr));
        QVERIFY(!QImage::fromData(bytes).isNull());
    }
    // 包可被漫画阅读内核正常打开
    BookFile exported;
    exported.kind = FileKind::Cbz;
    exported.path = def.outputPath;
    ComicDocument doc;
    QVERIFY2(doc.open(exported, QStringLiteral("auto"), &error), qPrintable(error));
    QCOMPARE(doc.pageCount(), 3);

    // 目标同名已存在时追回 (2)，不覆盖
    const ExportService::Result again = exp.exportBook(*book, files, ExportService::Mode::Default,
                                                       outDir + QStringLiteral("/pack.cbz"));
    QVERIFY2(again.ok, qPrintable(again.message));
    QVERIFY(again.outputPath != def.outputPath);
    QVERIFY(again.outputPath.contains(QStringLiteral("(2)")));
}

void ImportTests::episodesAddReadAndDetach()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    const QString ep1 = tmp.filePath(QStringLiteral("src/第一话"));
    const QString ep2 = tmp.filePath(QStringLiteral("src/第二话"));
    QVERIFY(writeBytes(ep1 + QStringLiteral("/p1.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(ep1 + QStringLiteral("/p2.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(ep2 + QStringLiteral("/a.png"), makePng(Qt::blue)));
    QVERIFY(writeBytes(ep2 + QStringLiteral("/b.png"), makePng(Qt::yellow)));
    QVERIFY(writeBytes(ep2 + QStringLiteral("/c.png"), makePng(Qt::gray)));

    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));
    ImportService service(db, root);
    const ImportResult imported = service.importOne(ep1);
    QVERIFY2(imported.status == ImportStatus::Imported, qPrintable(imported.message));

    const EpisodeAddResult added = service.addEpisodeToBook(imported.bookId, ep2);
    QVERIFY2(added.ok, qPrintable(added.message));
    QCOMPARE(added.pageCount, 3);
    QList<BookFile> files = FileDao(db).listByBook(imported.bookId);
    QCOMPARE(files.size(), 2);
    QCOMPARE(files.at(1).sortOrder, 1);
    QList<Chapter> chapters = ChapterDao(db).listByBook(imported.bookId);
    QCOMPARE(chapters.size(), 2);
    QCOMPARE(chapters.at(0).title, QStringLiteral("第一话"));
    QCOMPARE(chapters.at(1).title, QStringLiteral("第二话"));
    QCOMPARE(chapters.at(1).wordCount, 3);

    const EpisodeAddResult dup = service.addEpisodeToBook(imported.bookId, ep2);
    QVERIFY(!dup.ok);
    QCOMPARE(FileDao(db).listByBook(imported.bookId).size(), 2);

    ComicSeries series;
    QVERIFY2(series.open(files, QStringLiteral("auto"), &error), qPrintable(error));
    QCOMPARE(series.episodeCount(), 2);
    QCOMPARE(series.pageCount(), 5);
    QCOMPARE(series.episodePageCount(0), 2);
    QCOMPARE(series.episodePageCount(1), 3);
    QCOMPARE(series.episodeOfPage(0), 0);
    QCOMPARE(series.episodeOfPage(2), 1);
    QCOMPARE(series.fileIdOfPage(2), files.at(1).id);
    QCOMPARE(series.episodeTitle(1), QStringLiteral("第二话"));
    QVERIFY(!series.image(4).isNull());

    // 合并后的书：整本简介是多集合集，同时每集在 chapters 里各自保存自己的简介 / 作者
    {
        Book orig = *BookDao(db).findById(imported.bookId);
        orig.title = QStringLiteral("合集");
        orig.author = QStringLiteral("测试作者");
        orig.description = QStringLiteral("第一话简介\n\n第二话简介");
        QVERIFY(BookDao(db).update(orig));
        QSqlQuery uq(db.db());
        uq.prepare(QStringLiteral("UPDATE chapters SET description = ?, author = ? WHERE book_id = ? AND file_id = ?"));
        uq.addBindValue(QStringLiteral("第一话简介"));
        uq.addBindValue(QStringLiteral("测试作者"));
        uq.addBindValue(imported.bookId);
        uq.addBindValue(files.at(0).id);
        QVERIFY(uq.exec());
        uq.prepare(QStringLiteral("UPDATE chapters SET description = ?, author = ? WHERE book_id = ? AND file_id = ?"));
        uq.addBindValue(QStringLiteral("第二话简介"));
        uq.addBindValue(QStringLiteral("测试作者"));
        uq.addBindValue(imported.bookId);
        uq.addBindValue(files.at(1).id);
        QVERIFY(uq.exec());
    }

    qint64 newBookId = 0;
    QString msg;
    QVERIFY2(service.detachEpisode(imported.bookId, files.at(1).id, &newBookId, &msg, &error),
             qPrintable(error));
    QVERIFY(newBookId > 0);
    QCOMPARE(FileDao(db).listByBook(imported.bookId).size(), 1);
    QCOMPARE(ChapterDao(db).listByBook(imported.bookId).size(), 1);
    const std::optional<Book> nb = BookDao(db).findById(newBookId);
    QVERIFY(nb.has_value());
    // 拆出的新书用自己的标题与简介，而不是「合集 · 第二话」和空简介
    QCOMPARE(nb->title, QStringLiteral("第二话"));
    QCOMPARE(nb->description, QStringLiteral("第二话简介"));
    QCOMPARE(nb->author, QStringLiteral("测试作者"));
    QVERIFY(QFileInfo::exists(nb->coverPath));
    // 原书只剩第一话，恢复成第一话自己的标题与简介
    const std::optional<Book> origAfter = BookDao(db).findById(imported.bookId);
    QVERIFY(origAfter.has_value());
    QCOMPARE(origAfter->title, QStringLiteral("第一话"));
    QCOMPARE(origAfter->description, QStringLiteral("第一话简介"));
    const QList<BookFile> newFiles = FileDao(db).listByBook(newBookId);
    QCOMPARE(newFiles.size(), 1);
    QCOMPARE(newFiles.first().md5, added.fileId ? files.at(1).md5 : QString());
    ComicSeries detached;
    QVERIFY2(detached.open(newFiles, QStringLiteral("auto"), &error), qPrintable(error));
    QCOMPARE(detached.pageCount(), 3);

    // 只剩一集不能再移出
    QVERIFY(!service.detachEpisode(imported.bookId, FileDao(db).listByBook(imported.bookId).first().id,
                                    nullptr, nullptr, &error));
}

void ImportTests::folderImportAnalysisAndEpisodeBundle()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));
    ImportService service(db, root);

    const QString src = tmp.filePath(QStringLiteral("importFolder"));
    QVERIFY(writeBytes(src + QStringLiteral("/SeriesA/E01.cbz"),
                       buildZip({ { QByteArray("1.png"), makePng(Qt::red), true },
                                   { QByteArray("2.png"), makePng(Qt::green), true } })));
    QVERIFY(writeBytes(src + QStringLiteral("/SeriesA/E02.cbz"),
                       buildZip({ { QByteArray("1.png"), makePng(Qt::blue), true },
                                   { QByteArray("2.png"), makePng(Qt::yellow), true },
                                   { QByteArray("3.png"), makePng(Qt::gray), true } })));
    QVERIFY(writeBytes(src + QStringLiteral("/SeriesA/extra.epub"), QByteArray("unsupported")));
    QVERIFY(writeBytes(src + QStringLiteral("/SeriesB/Vol1/1.png"), makePng(Qt::cyan)));
    QVERIFY(writeBytes(src + QStringLiteral("/SeriesB/Vol1/sub/2.png"), makePng(Qt::magenta)));
    QVERIFY(writeBytes(src + QStringLiteral("/SeriesB/Vol1/notes.txt"), QByteArray("sidecar")));
    QVERIFY(writeBytes(src + QStringLiteral("/Standalone.cbz"),
                       buildZip({ { QByteArray("1.png"), makePng(Qt::darkRed), true } })));
    QVERIFY(writeBytes(src + QStringLiteral("/Novel.txt"),
                       QByteArray("第一章 开始\r\n内容甲。\r\n\r\n第二章 继续\r\n内容乙。\r\n")));
    QVERIFY(writeBytes(src + QStringLiteral("/broken.cbz"), QByteArray("not a zip")));

    const FolderImportAnalysis analysis = ImportFolderAnalyzer::analyze(src);
    QCOMPARE(analysis.items.size(), 5);
    QCOMPARE(analysis.comicCount(), 4);
    QCOMPARE(analysis.novelCount(), 1);
    QCOMPARE(analysis.totalComicPages(), 8);
    QCOMPARE(analysis.totalNovelChapters(), 2);
    QVERIFY(analysis.skippedCount >= 2);
    QVERIFY(analysis.hasSubfolderGroups());
    QVERIFY(!analysis.allComics());
    QVERIFY(!analysis.canBundleEpisodes());

    auto findItem = [&analysis](const QString &suffix) -> const FolderImportItem * {
        for (const FolderImportItem &item : analysis.items) {
            if (item.path.endsWith(suffix, Qt::CaseInsensitive))
                return &item;
        }
        return nullptr;
    };
    const FolderImportItem *e01 = findItem(QStringLiteral("/SeriesA/E01.cbz"));
    QVERIFY(e01);
    QCOMPARE(e01->bookType, BookType::Comic);
    QCOMPARE(e01->kind, FileKind::Cbz);
    QCOMPARE(e01->format, QStringLiteral("CBZ"));
    QCOMPARE(e01->unitCount, 2);
    QVERIFY(e01->episodeCapable);
    QCOMPARE(e01->groupName, QStringLiteral("SeriesA"));
    QCOMPARE(e01->displayName, QStringLiteral("E01"));

    const FolderImportItem *vol1 = findItem(QStringLiteral("/SeriesB/Vol1"));
    QVERIFY(vol1);
    QCOMPARE(vol1->kind, FileKind::Folder);
    QCOMPARE(vol1->format, QStringLiteral("文件夹"));
    QCOMPARE(vol1->unitCount, 2);   // 嵌套散图 + 子目录；notes.txt 按附件忽略
    QVERIFY(vol1->episodeCapable);
    QCOMPARE(vol1->groupName, QStringLiteral("SeriesB"));

    const FolderImportItem *novel = findItem(QStringLiteral("/Novel.txt"));
    QVERIFY(novel);
    QCOMPARE(novel->bookType, BookType::Novel);
    QCOMPARE(novel->format, QStringLiteral("TXT"));
    QCOMPARE(novel->unitCount, 2);
    QVERIFY(!novel->episodeCapable);

    // 单独的纯图片文件夹：整包作为一本漫画（与 importFolder 既有规则一致）
    const QString comicDir = tmp.filePath(QStringLiteral("comicDir"));
    QVERIFY(writeBytes(comicDir + QStringLiteral("/p1.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(comicDir + QStringLiteral("/chapter2/p10.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(comicDir + QStringLiteral("/notes.txt"), QByteArray("not a novel")));
    const FolderImportAnalysis dirAnalysis = ImportFolderAnalyzer::analyze(comicDir);
    QCOMPARE(dirAnalysis.items.size(), 1);
    QCOMPARE(dirAnalysis.items.first().kind, FileKind::Folder);
    QCOMPARE(dirAnalysis.items.first().unitCount, 2);
    QCOMPARE(dirAnalysis.items.first().groupName, QString());

    // 同名规律的连载 CBZ：识别为可分集，并保持按页码自然排序
    const QString seriesDir = tmp.filePath(QStringLiteral("series"));
    QVERIFY(writeBytes(seriesDir + QStringLiteral("/Test_Series_E01.cbz"),
                       buildZip({ { QByteArray("1.png"), makePng(Qt::red), true },
                                   { QByteArray("2.png"), makePng(Qt::green), true } })));
    QVERIFY(writeBytes(seriesDir + QStringLiteral("/Test_Series_E02.cbz"),
                       buildZip({ { QByteArray("1.png"), makePng(Qt::blue), true },
                                   { QByteArray("2.png"), makePng(Qt::yellow), true },
                                   { QByteArray("3.png"), makePng(Qt::gray), true } })));
    QVERIFY(writeBytes(seriesDir + QStringLiteral("/Test_Series_E10.cbz"),
                       buildZip({ { QByteArray("1.png"), makePng(Qt::cyan), true } })));
    const FolderImportAnalysis seriesAnalysis = ImportFolderAnalyzer::analyze(seriesDir);
    QCOMPARE(seriesAnalysis.items.size(), 3);
    QVERIFY(seriesAnalysis.allComics());
    QVERIFY(seriesAnalysis.allEpisodeCapable());
    QVERIFY(seriesAnalysis.canBundleEpisodes());
    QVERIFY(seriesAnalysis.looksLikeEpisodeSeries());
    QCOMPARE(seriesAnalysis.items.at(0).displayName, QStringLiteral("Test_Series_E01"));
    QCOMPARE(seriesAnalysis.items.at(1).displayName, QStringLiteral("Test_Series_E02"));
    QCOMPARE(seriesAnalysis.items.at(2).displayName, QStringLiteral("Test_Series_E10"));

    // importEpisodeBundle：按顺序创建一本合集，每项成为一个分集，标题改成合集名
    QStringList paths;
    for (const FolderImportItem &item : seriesAnalysis.items)
        paths << item.path;
    QList<int> progressCalls;
    const ImportSummary summary = service.importEpisodeBundle(
            QStringLiteral("测试连载合集"), paths,
            [&](int done, int total, const QString &) {
                QCOMPARE(total, 3);
                progressCalls << done;
            });
    QCOMPARE(progressCalls, QList<int>({ 1, 2, 3 }));
    QCOMPARE(summary.imported(), 1);
    QCOMPARE(summary.failed(), 0);
    QCOMPARE(summary.results.size(), 1);
    const qint64 bookId = summary.results.first().bookId;
    QVERIFY(bookId > 0);
    QCOMPARE(summary.results.first().title, QStringLiteral("测试连载合集"));
    QCOMPARE(summary.results.first().pageCount, 6);
    const std::optional<Book> bundle = BookDao(db).findById(bookId);
    QVERIFY(bundle.has_value());
    QCOMPARE(bundle->title, QStringLiteral("测试连载合集"));
    QCOMPARE(bundle->type, BookType::Comic);
    QCOMPARE(bundle->episodeKind, CollectionKind::Ordered);
    const QList<BookFile> files = FileDao(db).listByBook(bookId);
    QCOMPARE(files.size(), 3);
    const QList<Chapter> chapters = ChapterDao(db).listByBook(bookId);
    QCOMPARE(chapters.size(), 3);
    QCOMPARE(chapters.at(0).title, QStringLiteral("Test_Series_E01"));
    QCOMPARE(chapters.at(1).title, QStringLiteral("Test_Series_E02"));
    QCOMPARE(chapters.at(2).title, QStringLiteral("Test_Series_E10"));
    QCOMPARE(chapters.at(0).wordCount, 2);
    QCOMPARE(chapters.at(1).wordCount, 3);
    QCOMPARE(chapters.at(2).wordCount, 1);
    ComicSeries series;
    QVERIFY2(series.open(files, QStringLiteral("auto"), &error), qPrintable(error));
    QCOMPARE(series.episodeCount(), 3);
    QCOMPARE(series.pageCount(), 6);
}

void ImportTests::realSamplesCorpus()
{
    const QString samplesDir = QStringLiteral("F:/my/MojuanReader-testdata/samples");
    if (!QDir(samplesDir).exists())
        QSKIP("本机没有 F:/my/MojuanReader-testdata/samples，跳过真实样本回归");

    QStringList paths;
    const QDir samples(samplesDir);
    const QStringList series = samples.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &s : series) {
        const QDir seriesDir(samples.filePath(s));
        const QStringList entries = seriesDir.entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &name : entries) {
            const QFileInfo info(seriesDir.filePath(name));
            if (info.isDir()) {
                paths << info.absoluteFilePath();
            } else if (info.suffix().toLower() == QLatin1String("cbz")
                       || info.suffix().toLower() == QLatin1String("zip")) {
                paths << info.absoluteFilePath();
            }
        }
    }
    QCOMPARE(paths.size(), 17);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.filePath(QStringLiteral("library"));
    Database db(tmp.filePath(QStringLiteral("library/mojuan.db")));
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));

    ImportOptions options;
    options.fileTransferRule = QStringLiteral("link");   // 真实样本只读引用，不复制 100MB
    ImportService service(db, root, options);
    const ImportSummary summary = service.importPaths(paths);
    QCOMPARE(summary.imported(), 17);
    QCOMPARE(summary.failed(), 0);
    QCOMPARE(summary.duplicates(), 0);
    int totalPages = 0;
    for (const ImportResult &r : summary.results) {
        totalPages += r.pageCount;
        QVERIFY2(QFileInfo::exists(r.coverPath), qPrintable(r.sourcePath));
    }
    QCOMPARE(totalPages, 183);
    QCOMPARE(bookCount(db), 17);
}

QTEST_MAIN(ImportTests)
#include "import_tests.moc"
