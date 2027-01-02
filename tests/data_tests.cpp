#include <QtTest>

#include <QDateTime>
#include <QFile>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>

#include "app/AppSettings.h"
#include "data/BookDao.h"
#include "data/ChapterDao.h"
#include "data/CoverDao.h"
#include "data/DaoUtil.h"
#include "data/Database.h"
#include "data/FileDao.h"
#include "data/OrganizationDao.h"
#include "data/ReadingDao.h"
#include "data/TagCatalog.h"

namespace {

Book makeBook(BookType type, const QString &title, const QString &author = QString(),
              const QString &published = QString())
{
    Book b;
    b.type = type;
    b.title = title;
    b.author = author;
    b.publishedOn = published;
    return b;
}

int scalarInt(Database &db, const QString &sql)
{
    QSqlQuery q(db.db());
    if (!q.exec(sql) || !q.next())
        return -1;
    return q.value(0).toInt();
}

QStringList stringsOf(const QList<BookSummary> &list)
{
    QStringList out;
    for (const BookSummary &s : list)
        out << s.book.title;
    return out;
}

} // namespace

class DataTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    // 数据库 / 迁移
    void migrationCreatesSchema();
    void openCreatesParentDirectories();
    void reopenPersistsData();

    // DAO
    void bookCrudAndFilters();
    void bookAliasesAndSearch();
    void coverDaoMultiCovers();
    void fileDaoAndCascade();
    void chapterReplaceIsTransactional();
    void readingProgressUpsert();
    void historyStatsAndPrune();
    void statsRangesHoursAndTopBooks();
    void readingListReorder();
    void organizationTags();
    void organizationCollections();
    void collectionNestingMoveAndOrder();
    void organizationFavoriteFolders();
    void organizationCategories();
    void shelfExtendedFiltersAndSorts();
    void shelfDefaultSettings();
    void deletingBookCascadesEverything();

    // AppSettings
    void tagCatalogIntegrity();
    void customTagCatalogAndSettings();
    void appSettingsDefaults();
    void appSettingsClampingAndSignals();
    void appSettingsPersistenceAndInvalidRawValues();
    void appLockPasswordHashOnly();

private:
    QString newDbPath() { return m_dir.filePath(QStringLiteral("test_%1.db").arg(++m_counter)); }

    QTemporaryDir m_dir;
    int m_counter = 0;
};

void DataTests::initTestCase()
{
    QVERIFY(m_dir.isValid());
}

// ======================= 数据库 / 迁移 =======================

void DataTests::migrationCreatesSchema()
{
    Database db(newDbPath());
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));
    QVERIFY(db.isOpen());
    QCOMPARE(db.schemaVersion(&error), Database::kSchemaVersion);

    // PRAGMA 生效
    QSqlQuery q(db.db());
    QVERIFY(q.exec(QStringLiteral("PRAGMA foreign_keys")) && q.next());
    QCOMPARE(q.value(0).toInt(), 1);
    QVERIFY(q.exec(QStringLiteral("PRAGMA journal_mode")) && q.next());
    QCOMPARE(q.value(0).toString().toLower(), QStringLiteral("wal"));
    QVERIFY(q.exec(QStringLiteral("PRAGMA busy_timeout")) && q.next());
    QCOMPARE(q.value(0).toInt(), 5000);

    const QStringList expected = {
        "meta", "books", "book_files", "chapters", "reading_progress", "reading_history",
        "reading_list", "tags", "book_tags", "collections", "collection_books",
        "favorite_folders", "favorite_books", "categories", "book_categories",
        "book_comic_modes", "book_aliases", "book_covers",
    };
    for (const QString &table : expected) {
        const int n = scalarInt(db, QStringLiteral(
            "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='%1'").arg(table));
        QVERIFY2(n == 1, qPrintable(QStringLiteral("缺少表: %1").arg(table)));
    }

    // 再打开一次（第二个连接）不应重复迁移，版本保持不变
    Database db2(db.path());
    QVERIFY2(db2.open(&error), qPrintable(error));
    QCOMPARE(db2.schemaVersion(&error), Database::kSchemaVersion);

    // 关闭后再开（同一个 Database 对象）仍正常
    db.close();
    QVERIFY(!db.isOpen());
    QVERIFY2(db.open(&error), qPrintable(error));
    QCOMPARE(db.schemaVersion(&error), Database::kSchemaVersion);
}

void DataTests::openCreatesParentDirectories()
{
    const QString path = m_dir.filePath(QStringLiteral("nested/deeper/mojuan.db"));
    QVERIFY(!QFileInfo::exists(path));
    Database db(path);
    QString error;
    QVERIFY2(db.open(&error), qPrintable(error));
    QVERIFY(QFileInfo::exists(path));
    db.close();
    QVERIFY(!db.isOpen());
}

void DataTests::reopenPersistsData()
{
    const QString path = newDbPath();
    qint64 id = 0;
    {
        Database db(path);
        QVERIFY(db.open());
        BookDao books(db);
        id = books.insert(makeBook(BookType::Novel, QStringLiteral("persist me")));
        QVERIFY(id > 0);
    }
    {
        Database db(path);
        QString error;
        QVERIFY2(db.open(&error), qPrintable(error));
        QCOMPARE(db.schemaVersion(), Database::kSchemaVersion);
        BookDao books(db);
        auto b = books.findById(id);
        QVERIFY(b.has_value());
        QCOMPARE(b->title, QStringLiteral("persist me"));
        QCOMPARE(b->type, BookType::Novel);
    }
}

// ======================= BookDao =======================

void DataTests::bookCrudAndFilters()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao dao(db);
    QString error;

    // 插入校验
    QCOMPARE(dao.insert(makeBook(BookType::Comic, QStringLiteral("  ")), &error), -1);
    QVERIFY(!error.isEmpty());
    error.clear();

    Book c1 = makeBook(BookType::Comic, QStringLiteral("海边的漫画"), QStringLiteral("张三"),
                       QStringLiteral("2024-05"));
    c1.originalTitle = QStringLiteral("Seaside Comic");
    c1.description = QStringLiteral("一部关于夏天与海的故事");
    c1.createdAt = 100;
    c1.updatedAt = 500;
    const qint64 idC1 = dao.insert(c1, &error);
    QVERIFY2(idC1 > 0, qPrintable(error));

    Book c2 = makeBook(BookType::Comic, QStringLiteral("100% 纯爱"), QStringLiteral("李四"),
                       QStringLiteral("2023-01"));
    c2.createdAt = 200;
    c2.updatedAt = 200;
    const qint64 idC2 = dao.insert(c2);

    Book n1 = makeBook(BookType::Novel, QStringLiteral("A 小径分岔的花园"), QStringLiteral("博尔赫斯"),
                       QStringLiteral("2025-08"));
    n1.createdAt = 300;
    n1.updatedAt = 300;
    const qint64 idN1 = dao.insert(n1);

    Book c3 = makeBook(BookType::Comic, QStringLiteral("under_score"), QStringLiteral("王五"),
                       QString());
    c3.createdAt = 400;
    c3.updatedAt = 100;
    const qint64 idC3 = dao.insert(c3);

    // findById
    auto found = dao.findById(idC1);
    QVERIFY(found.has_value());
    QCOMPARE(found->title, c1.title);
    QCOMPARE(found->originalTitle, c1.originalTitle);
    QCOMPARE(found->author, c1.author);
    QCOMPARE(found->description, c1.description);
    QCOMPARE(found->publishedOn, c1.publishedOn);
    QCOMPARE(found->sourceKey, QStringLiteral("local"));
    QCOMPARE(found->createdAt, 100);
    QCOMPARE(found->updatedAt, 500);
    QCOMPARE(found->type, BookType::Comic);
    QVERIFY(!dao.findById(99999).has_value());

    // 过滤
    QCOMPARE(dao.count(), 4);
    ShelfQuery q;
    q.type = BookType::Comic;
    QCOMPARE(dao.count(q), 3);
    q.type = BookType::Novel;
    QCOMPARE(dao.count(q), 1);

    // 搜索：标题 / 原标题 / 作者 / 简介
    q = ShelfQuery();
    q.search = QStringLiteral("Seaside");
    QCOMPARE(stringsOf(dao.list(q)), QStringList{QStringLiteral("海边的漫画")});
    q.search = QStringLiteral("博尔赫斯");
    QCOMPARE(stringsOf(dao.list(q)), QStringList{QStringLiteral("A 小径分岔的花园")});
    q.search = QStringLiteral("夏天");
    QCOMPARE(stringsOf(dao.list(q)), QStringList{QStringLiteral("海边的漫画")});

    // LIKE 通配符要按字面匹配：% 和 _ 不是通配符
    q.search = QStringLiteral("%");
    QCOMPARE(stringsOf(dao.list(q)), QStringList{QStringLiteral("100% 纯爱")});
    q.search = QStringLiteral("_");
    QCOMPARE(stringsOf(dao.list(q)), QStringList{QStringLiteral("under_score")});
    q.search = QStringLiteral("不存在的关键词");
    QVERIFY(dao.list(q).isEmpty());
    QCOMPARE(dao.count(q), 0);

    // 排序：标题升序（COLLATE NOCASE）
    q = ShelfQuery();
    q.sort = ShelfQuery::Sort::TitleAsc;
    const QStringList byTitle = stringsOf(dao.list(q));
    QCOMPARE(byTitle.size(), 4);
    QCOMPARE(byTitle.at(0), QStringLiteral("100% 纯爱"));
    QCOMPARE(byTitle.at(1), QStringLiteral("A 小径分岔的花园"));
    QCOMPARE(byTitle.at(2), QStringLiteral("under_score"));
    QCOMPARE(byTitle.at(3), QStringLiteral("海边的漫画"));

    // 排序：最近更新
    q.sort = ShelfQuery::Sort::UpdatedDesc;
    QCOMPARE(stringsOf(dao.list(q)).first(), QStringLiteral("海边的漫画"));
    // 排序：最近添加
    q.sort = ShelfQuery::Sort::CreatedDesc;
    QCOMPARE(stringsOf(dao.list(q)), (QStringList{QStringLiteral("under_score"), QStringLiteral("A 小径分岔的花园"),
                                                   QStringLiteral("100% 纯爱"), QStringLiteral("海边的漫画")}));
    // 排序：出版时间，空值排最后
    q.sort = ShelfQuery::Sort::PublishedDesc;
    QCOMPARE(stringsOf(dao.list(q)), (QStringList{QStringLiteral("A 小径分岔的花园"), QStringLiteral("海边的漫画"),
                                                   QStringLiteral("100% 纯爱"), QStringLiteral("under_score")}));

    // 收藏排序 + favoriteOnly
    Book fav = *dao.findById(idC2);
    fav.favoriteLevel = 3;
    QVERIFY(dao.update(fav, &error));
    QCOMPARE(dao.findById(idC2)->favoriteLevel, 3);
    q = ShelfQuery();
    q.favoriteOnly = true;
    QCOMPARE(stringsOf(dao.list(q)), QStringList{QStringLiteral("100% 纯爱")});
    q.favoriteOnly = false;
    q.sort = ShelfQuery::Sort::FavoriteDesc;
    QCOMPARE(stringsOf(dao.list(q)).first(), QStringLiteral("100% 纯爱"));

    // 分页
    q = ShelfQuery();
    q.sort = ShelfQuery::Sort::TitleAsc;
    q.limit = 2;
    q.offset = 1;
    QCOMPARE(stringsOf(dao.list(q)), (QStringList{QStringLiteral("A 小径分岔的花园"), QStringLiteral("under_score")}));

    // 更新不存在的条目
    Book ghost = makeBook(BookType::Comic, QStringLiteral("ghost"));
    ghost.id = 99999;
    QVERIFY(!dao.update(ghost));

    // 删除
    QVERIFY(dao.remove(idC3));
    QVERIFY(!dao.remove(idC3));
    QCOMPARE(dao.count(), 3);
    Q_UNUSED(idN1);
}

// ======================= 别名（第 15 步） =======================

void DataTests::bookAliasesAndSearch()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao dao(db);
    QString error;

    Book a = makeBook(BookType::Novel, QStringLiteral("雾港来信"), QStringLiteral("林某"),
                      QStringLiteral("2024"));
    a.originalTitle = QStringLiteral("Letters from the Mist");
    const qint64 idA = dao.insert(a, &error);
    QVERIFY2(idA > 0, qPrintable(error));
    const qint64 idB = dao.insert(makeBook(BookType::Comic, QStringLiteral("完全无关的另一本书")));
    QVERIFY(idB > 0);

    QVERIFY(dao.aliasesFor(idA).isEmpty());
    QVERIFY(dao.setAliases(idA, { QStringLiteral(" 港湾 "), QStringLiteral("迷雾"),
                                  QStringLiteral("港湾"), QStringLiteral("   "),
                                  QStringLiteral("Harbor") }, &error));
    // 去空、去重（同一条重复只保留第一次出现）
    const QStringList stored = dao.aliasesFor(idA);
    QCOMPARE(stored, (QStringList{ QStringLiteral("港湾"), QStringLiteral("迷雾"), QStringLiteral("Harbor") }));

    auto titles = [&](const QString &keyword) {
        ShelfQuery q;
        q.search = keyword;
        return stringsOf(dao.list(q, &error));
    };
    // 用别名搜索：中文别名 / 外文别名都能找到
    QCOMPARE(titles(QStringLiteral("迷雾")), QStringList{ QStringLiteral("雾港来信") });
    QCOMPARE(titles(QStringLiteral("harbor")), QStringList{ QStringLiteral("雾港来信") });   // LIKE 不区分 ASCII 大小写
    // 书名 / 原名搜索仍然有效
    QCOMPARE(titles(QStringLiteral("雾港")), QStringList{ QStringLiteral("雾港来信") });
    QCOMPARE(titles(QStringLiteral("Mist")), QStringList{ QStringLiteral("雾港来信") });
    QCOMPARE(titles(QStringLiteral("完全无关")), QStringList{ QStringLiteral("完全无关的另一本书") });
    QVERIFY(titles(QStringLiteral("不存在")).isEmpty());

    // 再次设置会整体替换
    QVERIFY(dao.setAliases(idA, { QStringLiteral("新别名") }, &error));
    QCOMPARE(dao.aliasesFor(idA), QStringList{ QStringLiteral("新别名") });
    QVERIFY(titles(QStringLiteral("迷雾")).isEmpty());
    QCOMPARE(titles(QStringLiteral("新别名")), QStringList{ QStringLiteral("雾港来信") });

    // 删除条目级联清掉别名
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM book_aliases WHERE book_id = %1").arg(idA)), 1);
    QVERIFY(dao.remove(idA));
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM book_aliases WHERE book_id = %1").arg(idA)), 0);
    QVERIFY(dao.aliasesFor(idA).isEmpty());
}

void DataTests::coverDaoMultiCovers()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    CoverDao covers(db);
    QString error;

    const qint64 idA = books.insert(makeBook(BookType::Comic, QStringLiteral("多封面测试")), &error);
    QVERIFY2(idA > 0, qPrintable(error));
    const qint64 idB = books.insert(makeBook(BookType::Comic, QStringLiteral("另一本书")), &error);
    QVERIFY(idB > 0);

    // 封面库为空时 seed 只补一条，且不重复
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString legacy = dir.filePath(QStringLiteral("legacy.jpg"));
    QFile f(legacy);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("x");
    f.close();
    QVERIFY(covers.seedAutoIfEmpty(idA, legacy, &error));
    auto list = covers.listByBook(idA, &error);
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.first().source, QStringLiteral("auto"));
    QVERIFY(covers.seedAutoIfEmpty(idA, legacy, &error));
    QCOMPARE(covers.listByBook(idA, &error).size(), 1);

    // 追加手动 / 页面封面，按添加顺序排列
    const qint64 manualId = covers.add(idA, dir.filePath(QStringLiteral("custom.jpg")),
                                       QStringLiteral("manual"), 0, &error);
    QVERIFY2(manualId > 0, qPrintable(error));
    const qint64 pageId = covers.add(idA, dir.filePath(QStringLiteral("page.jpg")),
                                     QStringLiteral("page"), 7, &error);
    QVERIFY2(pageId > 0, qPrintable(error));
    list = covers.listByBook(idA, &error);
    QCOMPARE(list.size(), 3);
    QCOMPARE(list.at(1).source, QStringLiteral("manual"));
    QCOMPARE(list.at(2).source, QStringLiteral("page"));
    QCOMPARE(list.at(2).pageIndex, 7);

    // 切换当前封面会更新 books.cover_path；不能把别的书的封面设过来
    QVERIFY2(covers.setActive(idA, pageId, &error), qPrintable(error));
    QCOMPARE(books.findById(idA)->coverPath, dir.filePath(QStringLiteral("page.jpg")));
    const qint64 otherCover = covers.add(idB, dir.filePath(QStringLiteral("other.jpg")),
                                         QStringLiteral("manual"), 0, &error);
    QVERIFY(otherCover > 0);
    QVERIFY(!covers.setActive(idA, otherCover, &error));

    // 删除单条封面；删除书籍后其余封面级联清空
    QVERIFY(covers.remove(manualId, &error));
    QCOMPARE(covers.listByBook(idA, &error).size(), 2);
    QVERIFY(books.remove(idA, &error));
    QCOMPARE(covers.listByBook(idA, &error).size(), 0);
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM book_covers WHERE book_id = %1").arg(idB)), 1);
}

// ======================= FileDao =======================

void DataTests::fileDaoAndCascade()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    FileDao files(db);
    const qint64 bookId = books.insert(makeBook(BookType::Comic, QStringLiteral("file test")));
    QVERIFY(bookId > 0);
    QString error;

    BookFile f1;
    f1.bookId = bookId;
    f1.path = QStringLiteral("D:/books/one.zip");
    f1.kind = FileKind::Zip;
    f1.fileSize = 12345;
    f1.md5 = QStringLiteral("aaa111");
    f1.sortOrder = 2;
    const qint64 id1 = files.add(f1, &error);
    QVERIFY2(id1 > 0, qPrintable(error));

    BookFile f2;
    f2.bookId = bookId;
    f2.path = QStringLiteral("D:/books/two");
    f2.kind = FileKind::Folder;
    f2.sortOrder = 1;
    f2.md5 = QStringLiteral("bbb222");
    const qint64 id2 = files.add(f2);

    BookFile f3;
    f3.bookId = bookId;
    f3.path = QStringLiteral("D:/books/three.cbz");
    f3.kind = FileKind::Cbz;
    f3.sortOrder = 2;
    const qint64 id3 = files.add(f3);

    // 排序：sort_order 升序，相同按 id
    const QList<BookFile> list = files.listByBook(bookId);
    QCOMPARE(list.size(), 3);
    QCOMPARE(list.at(0).id, id2);
    QCOMPARE(list.at(0).kind, FileKind::Folder);
    QCOMPARE(list.at(1).id, id1);
    QCOMPARE(list.at(2).id, id3);
    QCOMPARE(list.at(1).fileSize, qint64(12345));

    // 书架查询里的 fileCount 来自关联文件数
    ShelfQuery sq;
    const QList<BookSummary> sums = books.list(sq);
    QCOMPARE(sums.size(), 1);
    QCOMPARE(sums.first().fileCount, 3);

    // MD5 / 路径查找
    const QList<BookFile> byMd5 = files.findByMd5(QStringLiteral("aaa111"));
    QCOMPARE(byMd5.size(), 1);
    QCOMPARE(byMd5.first().id, id1);
    QVERIFY(files.findByMd5(QString()).isEmpty());
    auto byPath = files.findByPath(QStringLiteral("D:/books/three.cbz"));
    QVERIFY(byPath.has_value());
    QCOMPARE(byPath->id, id3);
    QVERIFY(!files.findByPath(QStringLiteral("D:/nope")).has_value());

    // 状态更新
    QVERIFY(files.setStatus(id1, FileStatus::Missing));
    QCOMPARE(files.findByPath(QStringLiteral("D:/books/one.zip"))->status, FileStatus::Missing);
    QVERIFY(!files.setStatus(99999, FileStatus::Broken));

    // update
    BookFile upd = *files.findByPath(QStringLiteral("D:/books/three.cbz"));
    upd.kind = FileKind::Other;
    upd.status = FileStatus::Broken;
    upd.fileSize = 999;
    QVERIFY(files.update(upd));
    const auto after = files.findByPath(QStringLiteral("D:/books/three.cbz"));
    QCOMPARE(after->kind, FileKind::Other);
    QCOMPARE(after->status, FileStatus::Broken);
    QCOMPARE(after->fileSize, qint64(999));

    // 非法外键应失败
    BookFile bad;
    bad.bookId = 99999;
    bad.path = QStringLiteral("D:/bad.zip");
    QCOMPARE(files.add(bad, &error), -1);
    QVERIFY(!error.isEmpty());

    // 删除文件
    QVERIFY(files.remove(id3));
    QVERIFY(!files.remove(id3));
    QCOMPARE(files.listByBook(bookId).size(), 2);

    // 删除条目 -> 关联文件级联删除
    QVERIFY(books.remove(bookId));
    QVERIFY(files.listByBook(bookId).isEmpty());
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM book_files")), 0);
}

// ======================= ChapterDao =======================

void DataTests::chapterReplaceIsTransactional()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    FileDao files(db);
    ChapterDao chapters(db);
    const qint64 bookId = books.insert(makeBook(BookType::Novel, QStringLiteral("chapters")));
    BookFile f;
    f.bookId = bookId;
    f.path = QStringLiteral("D:/novel.txt");
    f.kind = FileKind::Txt;
    const qint64 fileId = files.add(f);
    QString error;

    auto makeChapter = [&](int index, const QString &title, int words, qint64 fid) {
        Chapter c;
        c.bookId = bookId;
        c.fileId = fid;
        c.indexNo = index;
        c.title = title;
        c.wordCount = words;
        return c;
    };

    const qint64 oneId = chapters.add(makeChapter(1, QStringLiteral("第二章 插队"), 200, 0));
    QVERIFY(oneId > 0);
    QCOMPARE(chapters.countByBook(bookId), 1);
    const auto one = chapters.listByBook(bookId);
    QCOMPARE(one.size(), 1);
    QCOMPARE(one.first().fileId, 0);   // 可空字段写成了 NULL，再读回来是 0

    // 整本替换
    QList<Chapter> list = {
        makeChapter(0, QStringLiteral("序章"), 100, fileId),
        makeChapter(1, QStringLiteral("第一章"), 500, fileId),
        makeChapter(2, QStringLiteral("第二章"), 800, 0),
    };
    QVERIFY2(chapters.replaceForBook(bookId, list, &error), qPrintable(error));
    QCOMPARE(chapters.countByBook(bookId), 3);
    const QList<Chapter> after = chapters.listByBook(bookId);
    QCOMPARE(after.at(0).title, QStringLiteral("序章"));
    QCOMPARE(after.at(0).fileId, fileId);
    QCOMPARE(after.at(1).wordCount, 500);
    QCOMPARE(after.at(2).fileId, 0);

    // 替换中途失败：原来 3 章必须保留（事务回滚）
    QList<Chapter> bad = {
        makeChapter(0, QStringLiteral("新的第一章"), 10, fileId),
        makeChapter(1, QStringLiteral("引用不存在的文件"), 10, 99999),
    };
    QVERIFY(!chapters.replaceForBook(bookId, bad, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(chapters.countByBook(bookId), 3);
    QCOMPARE(chapters.listByBook(bookId).at(0).title, QStringLiteral("序章"));

    // 同名 index_no 违反唯一约束
    QCOMPARE(chapters.add(makeChapter(1, QStringLiteral("重复序号"), 10, 0)), -1);

    // 删除文件：章节保留，file_id 置空（ON DELETE SET NULL）
    QVERIFY(files.remove(fileId));
    const QList<Chapter> afterFileDelete = chapters.listByBook(bookId);
    QCOMPARE(afterFileDelete.size(), 3);
    QCOMPARE(afterFileDelete.at(0).fileId, 0);
    QCOMPARE(afterFileDelete.at(1).fileId, 0);

    // 清空
    QVERIFY(chapters.replaceForBook(bookId, {}, &error));
    QCOMPARE(chapters.countByBook(bookId), 0);

    // 删除条目 -> 章节级联删除
    const QList<Chapter> listWithoutFile = {
        makeChapter(0, QStringLiteral("序章"), 100, 0),
        makeChapter(1, QStringLiteral("第一章"), 500, 0),
    };
    QVERIFY2(chapters.replaceForBook(bookId, listWithoutFile, &error), qPrintable(error));
    QCOMPARE(chapters.countByBook(bookId), 2);
    QVERIFY(books.remove(bookId));
    QCOMPARE(chapters.countByBook(bookId), 0);
}

// ======================= ReadingDao：进度 =======================

void DataTests::readingProgressUpsert()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    FileDao files(db);
    ChapterDao chapters(db);
    ReadingDao reading(db);
    const qint64 bookId = books.insert(makeBook(BookType::Novel, QStringLiteral("progress")));
    BookFile f;
    f.bookId = bookId;
    f.path = QStringLiteral("D:/p.txt");
    const qint64 fileId = files.add(f);
    Chapter c;
    c.bookId = bookId;
    c.fileId = fileId;
    c.indexNo = 0;
    c.title = QStringLiteral("第一章");
    const qint64 chapterId = chapters.add(c);
    QString error;

    QVERIFY(!reading.progressFor(bookId).has_value());

    ReadingProgress p;
    p.bookId = bookId;
    p.fileId = fileId;
    p.chapterId = chapterId;
    p.pageIndex = 3;
    p.pageCount = 100;
    p.chapterIndex = 0;
    p.position = 0.25;
    p.percent = 12.5;
    p.finished = false;
    p.updatedAt = 1000;
    QVERIFY2(reading.saveProgress(p, &error), qPrintable(error));

    auto got = reading.progressFor(bookId);
    QVERIFY(got.has_value());
    QCOMPARE(got->pageIndex, 3);
    QCOMPARE(got->pageCount, 100);
    QCOMPARE(got->chapterId, chapterId);
    QCOMPARE(got->position, 0.25);
    QCOMPARE(got->percent, 12.5);
    QCOMPARE(got->finished, false);
    QCOMPARE(got->updatedAt, qint64(1000));

    // 再次保存 = 更新同一条（不是插入第二条）
    p.pageIndex = 50;
    p.chapterIndex = 2;
    p.percent = 50.0;
    p.finished = true;
    p.updatedAt = 2000;
    QVERIFY(reading.saveProgress(p));
    got = reading.progressFor(bookId);
    QCOMPARE(got->pageIndex, 50);
    QCOMPARE(got->chapterIndex, 2);
    QCOMPARE(got->percent, 50.0);
    QCOMPARE(got->finished, true);
    QCOMPARE(got->updatedAt, qint64(2000));
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM reading_progress")), 1);

    // 书架查询能带出进度，且支持“最近阅读”排序
    Book b2 = makeBook(BookType::Comic, QStringLiteral("another"));
    b2.id = books.insert(b2);
    QVERIFY(b2.id > 0);
    ShelfQuery sq;
    sq.sort = ShelfQuery::Sort::LastReadDesc;
    const QList<BookSummary> sums = books.list(sq);
    QCOMPARE(sums.size(), 2);
    QCOMPARE(sums.first().book.id, bookId);
    QCOMPARE(sums.first().percent, 50.0);
    QVERIFY(sums.first().finished);
    QCOMPARE(sums.first().lastReadAt, qint64(2000));
    QCOMPARE(sums.at(1).percent, 0.0);
    QVERIFY(!sums.at(1).finished);

    // 非法 book_id
    ReadingProgress bad;
    bad.bookId = 0;
    QVERIFY(!reading.saveProgress(bad, &error));
    bad.bookId = 99999;
    QVERIFY(!reading.saveProgress(bad));

    // 清空
    QVERIFY(reading.clearProgress(bookId));
    QVERIFY(!reading.progressFor(bookId).has_value());
    QVERIFY(!reading.clearProgress(bookId));

    // 每本漫画的阅读模式记忆（v2 book_comic_modes）：默认没有记录 → 空串；保存后可更新；清进度不丢
    QCOMPARE(reading.comicModeFor(bookId), QString());
    QVERIFY2(reading.saveComicMode(bookId, QStringLiteral("double"), &error), qPrintable(error));
    QCOMPARE(reading.comicModeFor(bookId), QStringLiteral("double"));
    QVERIFY(reading.saveProgress(p));
    QVERIFY(reading.saveComicMode(bookId, QStringLiteral("scroll")));
    QCOMPARE(reading.comicModeFor(bookId), QStringLiteral("scroll"));
    QVERIFY(reading.clearProgress(bookId));
    QCOMPARE(reading.comicModeFor(bookId), QStringLiteral("scroll"));
    QVERIFY(!reading.saveComicMode(bookId, QStringLiteral("bogus")));
    QVERIFY(!reading.saveComicMode(0, QStringLiteral("single")));
    QVERIFY(!reading.saveComicMode(99999, QStringLiteral("single")));
}

// ======================= ReadingDao：历史 / 统计 / 待读 =======================

void DataTests::historyStatsAndPrune()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    ReadingDao reading(db);

    const qint64 comicId = books.insert(makeBook(BookType::Comic, QStringLiteral("漫画甲")));
    const qint64 novelId = books.insert(makeBook(BookType::Novel, QStringLiteral("小说乙")));

    const qint64 day1 = QDateTime(QDate(2026, 1, 15), QTime(12, 0)).toSecsSinceEpoch();
    const qint64 day2 = QDateTime(QDate(2026, 1, 16), QTime(12, 0)).toSecsSinceEpoch();
    const qint64 day3 = QDateTime(QDate(2026, 1, 17), QTime(12, 0)).toSecsSinceEpoch();

    auto addHistory = [&](qint64 bookId, qint64 start, qint64 duration, const QString &detail, double percent) {
        HistoryEntry h;
        h.bookId = bookId;
        h.startedAt = start;
        h.endedAt = start + duration;
        h.durationSeconds = duration;
        h.detail = detail;
        h.percent = percent;
        return reading.addHistory(h);
    };

    QVERIFY(addHistory(comicId, day1, 600, QStringLiteral("第 1 话"), 10.0) > 0);
    QVERIFY(addHistory(novelId, day1 + 3600, 300, QStringLiteral("第 2 章"), 20.0) > 0);
    QVERIFY(addHistory(comicId, day2, 1200, QStringLiteral("第 5 话"), 45.0) > 0);
    QVERIFY(addHistory(novelId, day3, 900, QStringLiteral("第 9 章"), 80.0) > 0);

    // 非法 book_id
    HistoryEntry bad;
    QCOMPARE(reading.addHistory(bad), -1);
    bad.bookId = 99999;
    QCOMPARE(reading.addHistory(bad), -1);

    // 最近历史：按 started_at 倒序，带出书名和类型
    const QList<HistoryItem> recent = reading.recentHistory(3);
    QCOMPARE(recent.size(), 3);
    QCOMPARE(recent.at(0).bookTitle, QStringLiteral("小说乙"));
    QCOMPARE(recent.at(0).bookType, BookType::Novel);
    QCOMPARE(recent.at(0).entry.detail, QStringLiteral("第 9 章"));
    QCOMPARE(recent.at(1).bookTitle, QStringLiteral("漫画甲"));
    QCOMPARE(recent.at(1).bookType, BookType::Comic);
    QCOMPARE(recent.at(1).entry.durationSeconds, qint64(1200));
    QCOMPARE(recent.at(2).bookTitle, QStringLiteral("小说乙"));
    QCOMPARE(reading.recentHistory(100).size(), 4);

    // 某本书的历史
    const QList<HistoryEntry> comicHistory = reading.historyForBook(comicId);
    QCOMPARE(comicHistory.size(), 2);
    QCOMPARE(comicHistory.at(0).detail, QStringLiteral("第 5 话"));
    QCOMPARE(comicHistory.at(1).detail, QStringLiteral("第 1 话"));

    // 总计 / 计数 / 按 since 过滤
    QCOMPARE(reading.totalDurationSeconds(), qint64(600 + 300 + 1200 + 900));
    QCOMPARE(reading.historyCount(), 4);
    QCOMPARE(reading.totalDurationSeconds(day2), qint64(1200 + 900));
    QCOMPARE(reading.historyCount(day2), 2);

    // 按天聚合
    const QList<DailyReadingStat> daily = reading.durationByDay();
    QCOMPARE(daily.size(), 3);
    QCOMPARE(daily.at(0).day, QStringLiteral("2026-01-15"));
    QCOMPARE(daily.at(0).seconds, qint64(900));
    QCOMPARE(daily.at(0).sessions, 2);
    QCOMPARE(daily.at(1).day, QStringLiteral("2026-01-16"));
    QCOMPARE(daily.at(1).seconds, qint64(1200));
    QCOMPARE(daily.at(1).sessions, 1);
    QCOMPARE(daily.at(2).day, QStringLiteral("2026-01-17"));
    QCOMPARE(daily.at(2).seconds, qint64(900));
    const QList<DailyReadingStat> filtered = reading.durationByDay(day2);
    QCOMPARE(filtered.size(), 2);

    // 按漫画 / 小说分开统计（第 10 步阅读页筛选要用）
    QCOMPARE(reading.totalDurationSecondsFor(0, BookType::Comic), qint64(1800));
    QCOMPARE(reading.totalDurationSecondsFor(0, BookType::Novel), qint64(1200));
    QCOMPARE(reading.totalDurationSecondsFor(day2, BookType::Comic), qint64(1200));
    QCOMPARE(reading.historyCountFor(0, BookType::Comic), 2);
    QCOMPARE(reading.historyCountFor(0, BookType::Novel), 2);
    QCOMPARE(reading.historyCountFor(day2, BookType::Novel), 1);
    const QList<DailyReadingStat> comicDaily = reading.durationByDayFor(0, BookType::Comic);
    QCOMPARE(comicDaily.size(), 2);
    QCOMPARE(comicDaily.at(0).day, QStringLiteral("2026-01-15"));
    QCOMPARE(comicDaily.at(0).seconds, qint64(600));
    QCOMPARE(comicDaily.at(1).seconds, qint64(1200));
    const QList<DailyReadingStat> novelDaily = reading.durationByDayFor(day2, BookType::Novel);
    QCOMPARE(novelDaily.size(), 1);
    QCOMPARE(novelDaily.at(0).day, QStringLiteral("2026-01-17"));
    QCOMPARE(novelDaily.at(0).seconds, qint64(900));
    QCOMPARE(reading.durationByDayFor(0, BookType::Novel).size(), 2);

    // 裁剪：只保留最近 keep 条
    QCOMPARE(reading.pruneHistory(2), 2);
    QCOMPARE(reading.historyCount(), 2);
    const QList<HistoryItem> left = reading.recentHistory(10);
    QCOMPARE(left.size(), 2);
    QCOMPARE(left.at(0).entry.detail, QStringLiteral("第 9 章"));
    QCOMPARE(left.at(1).entry.detail, QStringLiteral("第 5 话"));

    // keep 更大时什么都不删
    QCOMPARE(reading.pruneHistory(10), 0);
    QCOMPARE(reading.historyCount(), 2);
    // keep = 0 清空
    QCOMPARE(reading.pruneHistory(0), 2);
    QCOMPARE(reading.historyCount(), 0);
    QCOMPARE(reading.totalDurationSeconds(), qint64(0));
}

void DataTests::statsRangesHoursAndTopBooks()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    ReadingDao reading(db);

    const qint64 comicId = books.insert(makeBook(BookType::Comic, QStringLiteral("统计漫画")));
    const qint64 novelId = books.insert(makeBook(BookType::Novel, QStringLiteral("统计小说")));

    auto epoch = [](const QDate &d, const QTime &t) {
        return QDateTime(d, t).toSecsSinceEpoch();
    };
    auto addHistory = [&](qint64 bookId, const QDate &d, const QTime &t, qint64 duration) {
        HistoryEntry h;
        h.bookId = bookId;
        h.startedAt = epoch(d, t);
        h.endedAt = h.startedAt + duration;
        h.durationSeconds = duration;
        h.detail = QStringLiteral("测试");
        h.percent = 10.0;
        return reading.addHistory(h) > 0;
    };

    const QDate d1(2026, 3, 5);
    const QDate d2(2026, 3, 6);
    const QDate d3(2026, 3, 7);
    QVERIFY(addHistory(comicId, d1, QTime(9, 10), 600));
    QVERIFY(addHistory(comicId, d1, QTime(21, 30), 300));
    QVERIFY(addHistory(comicId, d2, QTime(9, 5), 1200));
    QVERIFY(addHistory(comicId, d3, QTime(22, 0), 900));
    QVERIFY(addHistory(novelId, d2, QTime(14, 0), 400));

    // 带结束时间的按天聚合：[d1, d2) 只包含 d1
    const qint64 d1Start = epoch(d1, QTime(0, 0));
    const qint64 d2Start = epoch(d2, QTime(0, 0));
    const qint64 d3Start = epoch(d3, QTime(0, 0));
    const qint64 d4Start = epoch(d3.addDays(1), QTime(0, 0));
    const QList<DailyReadingStat> onlyD1 = reading.durationByDayRangeFor(d1Start, d2Start, std::nullopt);
    QCOMPARE(onlyD1.size(), 1);
    QCOMPARE(onlyD1.at(0).day, QStringLiteral("2026-03-05"));
    QCOMPARE(onlyD1.at(0).seconds, qint64(900));
    QCOMPARE(onlyD1.at(0).sessions, 2);

    // 类型筛选 + 上界：只统计漫画，排除 d3
    const QList<DailyReadingStat> comicD1D2 = reading.durationByDayRangeFor(d1Start, d3Start, BookType::Comic);
    QCOMPARE(comicD1D2.size(), 2);
    QCOMPARE(comicD1D2.at(0).seconds, qint64(900));
    QCOMPARE(comicD1D2.at(1).seconds, qint64(1200));
    QCOMPARE(comicD1D2.at(1).sessions, 1);

    // 按小时分布：24 个槽位，0 点与本地小时对应
    const QVector<qint64> allHours = reading.durationByHourFor(0, 0, std::nullopt);
    QCOMPARE(allHours.size(), 24);
    qint64 sum = 0;
    for (qint64 v : allHours)
        sum += v;
    QCOMPARE(sum, qint64(600 + 300 + 1200 + 900 + 400));
    QCOMPARE(allHours.at(9), qint64(1800));
    QCOMPARE(allHours.at(14), qint64(400));
    QCOMPARE(allHours.at(21), qint64(300));
    QCOMPARE(allHours.at(22), qint64(900));
    QCOMPARE(allHours.at(0), qint64(0));

    const QVector<qint64> comicHours = reading.durationByHourFor(0, 0, BookType::Comic);
    QCOMPARE(comicHours.at(9), qint64(1800));
    QCOMPARE(comicHours.at(14), qint64(0));
    QCOMPARE(comicHours.at(22), qint64(900));

    // 月报常读作品排行：按时长倒序、带书名 / 类型 / 次数，支持筛选与 limit
    const QList<ReadingBookStat> top = reading.topBooksFor(d1Start, d4Start, std::nullopt, 5);
    QCOMPARE(top.size(), 2);
    QCOMPARE(top.at(0).bookId, comicId);
    QCOMPARE(top.at(0).title, QStringLiteral("统计漫画"));
    QCOMPARE(top.at(0).type, BookType::Comic);
    QCOMPARE(top.at(0).seconds, qint64(3000));
    QCOMPARE(top.at(0).sessions, 4);
    QCOMPARE(top.at(1).bookId, novelId);
    QCOMPARE(top.at(1).type, BookType::Novel);
    QCOMPARE(top.at(1).seconds, qint64(400));
    QCOMPARE(reading.topBooksFor(d1Start, d4Start, std::nullopt, 1).size(), 1);
    const QList<ReadingBookStat> novelTop = reading.topBooksFor(d1Start, d4Start, BookType::Novel, 5);
    QCOMPARE(novelTop.size(), 1);
    QCOMPARE(novelTop.at(0).bookId, novelId);
    QVERIFY(reading.topBooksFor(d1Start, d2Start, BookType::Novel).isEmpty());
}

void DataTests::readingListReorder()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    ReadingDao reading(db);

    const qint64 a = books.insert(makeBook(BookType::Comic, QStringLiteral("A")));
    const qint64 b = books.insert(makeBook(BookType::Comic, QStringLiteral("B")));
    const qint64 c = books.insert(makeBook(BookType::Novel, QStringLiteral("C")));
    QString error;

    QVERIFY(!reading.addToReadingList(0, &error));
    QVERIFY(!reading.addToReadingList(99999));          // 外键约束
    QVERIFY(reading.readingList().isEmpty());

    QVERIFY(reading.addToReadingList(a));
    QVERIFY(reading.addToReadingList(b));
    QVERIFY(reading.addToReadingList(c));
    QVERIFY(reading.isInReadingList(a));
    QVERIFY(!reading.isInReadingList(99999));
    QVERIFY(!reading.isInReadingList(0));
    // 重复加入不改变顺序、不报错
    QVERIFY(reading.addToReadingList(a));

    auto ids = [&]() {
        QList<qint64> out;
        for (const ReadingListItem &item : reading.readingList())
            out << item.bookId;
        return out;
    };
    QCOMPARE(ids(), (QList<qint64>{a, b, c}));
    QCOMPARE(reading.readingList().at(0).sortOrder, 0);
    QCOMPARE(reading.readingList().at(2).sortOrder, 2);

    // 重排
    QVERIFY2(reading.reorderReadingList({c, a, b}, &error), qPrintable(error));
    QCOMPARE(ids(), (QList<qint64>{c, a, b}));
    QCOMPARE(reading.readingList().at(0).sortOrder, 0);
    QCOMPARE(reading.readingList().at(2).sortOrder, 2);

    // 移除
    QVERIFY(reading.removeFromReadingList(a));
    QVERIFY(!reading.removeFromReadingList(a));
    QVERIFY(!reading.isInReadingList(a));
    QCOMPARE(ids(), (QList<qint64>{c, b}));

    // 删除条目 -> 待读清单级联清掉
    QVERIFY(books.remove(c));
    QCOMPARE(ids(), QList<qint64>{b});
}

// ======================= OrganizationDao =======================

void DataTests::organizationTags()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    OrganizationDao org(db);
    const qint64 bookId = books.insert(makeBook(BookType::Comic, QStringLiteral("tagged")));
    QString error;

    QCOMPARE(org.ensureTag(QStringLiteral("  ")), -1);
    const qint64 t1 = org.ensureTag(QStringLiteral("奇幻"), QStringLiteral("genre"), &error);
    QVERIFY2(t1 > 0, qPrintable(error));
    QCOMPARE(org.ensureTag(QStringLiteral("奇幻"), QStringLiteral("genre")), t1);   // 幂等
    const qint64 t2 = org.ensureTag(QStringLiteral("奇幻"));                         // 不同 kind 是另一个标签
    QVERIFY(t2 > 0 && t2 != t1);
    const qint64 t3 = org.ensureTag(QStringLiteral("作者甲"), QStringLiteral("author"));
    QVERIFY(t3 > 0);

    QCOMPARE(org.findTagByName(QStringLiteral("奇幻"), QStringLiteral("genre"))->id, t1);
    QVERIFY(!org.findTagByName(QStringLiteral("不存在")).has_value());
    QCOMPARE(org.listTags().size(), 3);
    QCOMPARE(org.listTags(QStringLiteral("genre")).size(), 1);
    QCOMPARE(org.listTags(QStringLiteral("author")).first().name, QStringLiteral("作者甲"));

    QVERIFY(org.addTagToBook(bookId, t1));
    QVERIFY(org.addTagToBook(bookId, t1));   // 重复加入忽略
    QVERIFY(org.addTagToBook(bookId, t3));
    QVERIFY(!org.addTagToBook(bookId, 99999));   // 非法标签
    QCOMPARE(org.tagsForBook(bookId).size(), 2);

    // 按标签筛选书架
    ShelfQuery sq;
    sq.tagId = t1;
    QCOMPARE(books.list(sq).size(), 1);
    sq.tagId = t2;
    QCOMPARE(books.list(sq).size(), 0);

    QVERIFY(org.removeTagFromBook(bookId, t3));
    QVERIFY(!org.removeTagFromBook(bookId, t3));
    QCOMPARE(org.tagsForBook(bookId).size(), 1);

    // 删除标签 -> book_tags 级联清掉
    QVERIFY(org.deleteTag(t1));
    QVERIFY(!org.deleteTag(t1));
    QCOMPARE(org.tagsForBook(bookId).size(), 0);
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM book_tags")), 0);
}

void DataTests::organizationCollections()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    OrganizationDao org(db);
    const qint64 b1 = books.insert(makeBook(BookType::Comic, QStringLiteral("vol1")));
    const qint64 b2 = books.insert(makeBook(BookType::Comic, QStringLiteral("vol2")));
    const qint64 b3 = books.insert(makeBook(BookType::Comic, QStringLiteral("vol3")));
    QString error;

    Collection bad;
    QCOMPARE(org.createCollection(bad), -1);

    Collection ordered;
    ordered.name = QStringLiteral("某一部漫画");
    ordered.kind = CollectionKind::Ordered;
    const qint64 cid = org.createCollection(ordered, &error);
    QVERIFY2(cid > 0, qPrintable(error));

    Collection plain;
    plain.name = QStringLiteral("夏日推荐");
    plain.kind = CollectionKind::Unordered;
    const qint64 cid2 = org.createCollection(plain);
    QVERIFY(cid2 > 0 && cid2 != cid);

    auto c = org.findCollection(cid);
    QVERIFY(c.has_value());
    QCOMPARE(c->name, QStringLiteral("某一部漫画"));
    QCOMPARE(c->kind, CollectionKind::Ordered);
    QCOMPARE(c->parentId, qint64(0));
    QVERIFY(c->createdAt > 0);
    QVERIFY(!org.findCollection(99999).has_value());
    QCOMPARE(org.listCollections().size(), 2);

    // 加书 + 顺序 + 重复添加时更新
    QVERIFY(org.addBookToCollection(cid, b1, 1, QStringLiteral("第 2 卷")));
    QVERIFY(org.addBookToCollection(cid, b2, 0, QStringLiteral("第 1 卷")));
    QVERIFY(org.addBookToCollection(cid, b3, 2));
    QCOMPARE(org.booksInCollection(cid), (QList<qint64>{b2, b1, b3}));
    QVERIFY(org.addBookToCollection(cid, b1, 0, QStringLiteral("第 1 卷")));   // 更新已有关系
    QCOMPARE(org.booksInCollection(cid), (QList<qint64>{b1, b2, b3}));
    QVERIFY(!org.addBookToCollection(cid, 99999));
    QVERIFY(!org.addBookToCollection(99999, b1));

    // 按合集筛选书架
    ShelfQuery sq;
    sq.collectionId = cid;
    QCOMPARE(books.list(sq).size(), 3);

    QVERIFY(org.removeBookFromCollection(cid, b2));
    QVERIFY(!org.removeBookFromCollection(cid, b2));
    QCOMPARE(org.booksInCollection(cid), (QList<qint64>{b1, b3}));

    // 删除合集 -> 关系级联清除
    QVERIFY(org.deleteCollection(cid));
    QVERIFY(!org.deleteCollection(cid));
    QCOMPARE(org.booksInCollection(cid).size(), 0);
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM collection_books")), 0);
    QCOMPARE(org.listCollections().size(), 1);
}

void DataTests::collectionNestingMoveAndOrder()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    OrganizationDao org(db);
    const qint64 b1 = books.insert(makeBook(BookType::Comic, QStringLiteral("alpha")));
    const qint64 b2 = books.insert(makeBook(BookType::Comic, QStringLiteral("beta")));
    // 分集有序 / 无序：默认有序，可单独保存为无序
    QCOMPARE(books.findById(b1)->episodeKind, CollectionKind::Ordered);
    {
        Book epBook = *books.findById(b1);
        epBook.episodeKind = CollectionKind::Unordered;
        QVERIFY(books.update(epBook));
        QCOMPARE(books.findById(b1)->episodeKind, CollectionKind::Unordered);
        epBook.episodeKind = CollectionKind::Ordered;
        QVERIFY(books.update(epBook));
    }
    QString error;

    Collection mainCol;
    mainCol.name = QStringLiteral("主线合集");
    mainCol.kind = CollectionKind::Ordered;
    const qint64 c1 = org.createCollection(mainCol, &error);
    QVERIFY(c1 > 0);
    Collection childCol;
    childCol.name = QStringLiteral("支线合集");
    childCol.parentId = c1;
    const qint64 c2 = org.createCollection(childCol, &error);
    QVERIFY(c2 > 0);

    // 嵌套：父合集不能移动到自己的子合集下面，子合集可改挂到顶层
    Collection bad = *org.findCollection(c1);
    bad.parentId = c2;
    QVERIFY(!org.updateCollection(bad, &error));
    QVERIFY(!error.isEmpty());
    bad.parentId = c1;
    QVERIFY(!org.updateCollection(bad, &error));
    Collection moved = *org.findCollection(c2);
    moved.parentId = 0;
    QVERIFY(org.updateCollection(moved, &error));
    QCOMPARE(org.findCollection(c2)->parentId, qint64(0));
    moved.parentId = c1;
    QVERIFY(org.updateCollection(moved, &error));

    // 有序合集：排序、卷标与书架按合集内顺序返回
    QVERIFY(org.addBookToCollection(c1, b1, 10, QStringLiteral("第 2 卷")));
    QVERIFY(org.addBookToCollection(c1, b2, 5, QStringLiteral("第 1 卷")));
    ShelfQuery q;
    q.collectionId = c1;
    const QList<BookSummary> before = books.list(q);
    QCOMPARE(before.size(), 2);
    QCOMPARE(before.at(0).book.id, b2);
    QCOMPARE(before.at(1).book.id, b1);
    const QList<CollectionEntry> entries = org.collectionEntries(c1);
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries.at(0).bookId, b2);
    QCOMPARE(entries.at(0).label, QStringLiteral("第 1 卷"));

    QVERIFY(org.reorderCollectionBooks(c1, { b1, b2 }, &error));
    const QList<BookSummary> after = books.list(q);
    QCOMPARE(after.at(0).book.id, b1);
    QCOMPARE(after.at(1).book.id, b2);
    QVERIFY(org.setCollectionBookLabel(c1, b2, QStringLiteral("番外"), &error));
    QCOMPARE(org.collectionEntries(c1).at(1).label, QStringLiteral("番外"));

    // 跨合集移动：从原合集移除，追加到目标合集末尾
    QVERIFY(org.addBookToCollection(c2, b2, 0));
    QVERIFY(org.moveBookBetweenCollections(c1, c2, b1, &error));
    QCOMPARE(org.booksInCollection(c1), (QList<qint64>{ b2 }));
    QCOMPARE(org.booksInCollection(c2), (QList<qint64>{ b2, b1 }));
    QVERIFY(org.moveBookBetweenCollections(c1, c2, b1, &error));   // 幂等：不重复
    QCOMPARE(org.booksInCollection(c2).size(), 2);

    // 书架分组语义：一本书只属于一个分组，setBookCollection 会先清掉旧分组归属
    QVERIFY(org.setBookCollection(b2, c1, &error));
    QCOMPARE(org.booksInCollection(c1), (QList<qint64>{ b2 }));
    QCOMPARE(org.booksInCollection(c2), (QList<qint64>{ b1 }));
    QVERIFY(org.setBookCollection(b1, 0, &error));
    QVERIFY(org.booksInCollection(c2).isEmpty());

    // 删除父合集：子合集保留并提升为顶层
    QVERIFY(org.deleteCollection(c1));
    QVERIFY(org.findCollection(c2).has_value());
    QCOMPARE(org.findCollection(c2)->parentId, qint64(0));
}

void DataTests::organizationFavoriteFolders()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    OrganizationDao org(db);
    const qint64 b1 = books.insert(makeBook(BookType::Comic, QStringLiteral("fav1")));
    const qint64 b2 = books.insert(makeBook(BookType::Novel, QStringLiteral("fav2")));

    QCOMPARE(org.createFavoriteFolder(QStringLiteral(" ")), -1);
    const qint64 root = org.createFavoriteFolder(QStringLiteral("收藏夹"), 0, 0);
    const qint64 child = org.createFavoriteFolder(QStringLiteral("子文件夹"), root, 1);
    const qint64 other = org.createFavoriteFolder(QStringLiteral("另一个"), 0, 5);
    QVERIFY(root > 0 && child > 0 && other > 0);

    auto folders = org.listFavoriteFolders();
    QCOMPARE(folders.size(), 3);
    QCOMPARE(folders.at(0).name, QStringLiteral("收藏夹"));
    QCOMPARE(folders.at(0).parentId, qint64(0));
    QCOMPARE(folders.at(1).name, QStringLiteral("另一个"));
    QCOMPARE(folders.at(2).name, QStringLiteral("子文件夹"));
    QCOMPARE(folders.at(2).parentId, root);

    QVERIFY(org.addBookToFavoriteFolder(child, b1));
    QVERIFY(org.addBookToFavoriteFolder(child, b1));   // 忽略重复
    QVERIFY(org.addBookToFavoriteFolder(child, b2));
    QVERIFY(org.addBookToFavoriteFolder(other, b1));
    QVERIFY(!org.addBookToFavoriteFolder(99999, b1));
    QVERIFY(!org.addBookToFavoriteFolder(child, 99999));
    QCOMPARE(org.booksInFavoriteFolder(child).size(), 2);

    // 书架“只看收藏”包含：收藏夹里的书 + favorite_level > 0 的书
    Book lvl = *books.findById(b2);
    lvl.favoriteLevel = 1;
    QVERIFY(books.update(lvl));
    ShelfQuery sq;
    sq.favoriteOnly = true;
    QCOMPARE(books.list(sq).size(), 2);

    QVERIFY(org.removeBookFromFavoriteFolder(child, b2));
    QVERIFY(!org.removeBookFromFavoriteFolder(child, b2));
    QCOMPARE(org.booksInFavoriteFolder(child).size(), 1);

    // 删除父文件夹 -> 子文件夹和收藏关系都级联删掉
    QVERIFY(org.deleteFavoriteFolder(root));
    QVERIFY(!org.deleteFavoriteFolder(root));
    QCOMPARE(org.booksInFavoriteFolder(child).size(), 0);
    QCOMPARE(org.listFavoriteFolders().size(), 1);
    QCOMPARE(org.listFavoriteFolders().first().id, other);
    QCOMPARE(org.booksInFavoriteFolder(other).size(), 1);
}

void DataTests::organizationCategories()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    OrganizationDao org(db);
    const qint64 b1 = books.insert(makeBook(BookType::Comic, QStringLiteral("cat1")));
    const qint64 b2 = books.insert(makeBook(BookType::Novel, QStringLiteral("cat2")));

    QCOMPARE(org.createCategory(QStringLiteral("")), -1);
    const qint64 root = org.createCategory(QStringLiteral("漫画"), 0, 0);
    const qint64 child = org.createCategory(QStringLiteral("少年漫画"), root, 1);
    const qint64 other = org.createCategory(QStringLiteral("小说"), 0, 2);
    QVERIFY(root > 0 && child > 0 && other > 0);

    auto cats = org.listCategories();
    QCOMPARE(cats.size(), 3);
    QCOMPARE(cats.at(0).name, QStringLiteral("漫画"));
    QCOMPARE(cats.at(1).name, QStringLiteral("小说"));
    QCOMPARE(cats.at(2).name, QStringLiteral("少年漫画"));
    QCOMPARE(cats.at(2).parentId, root);

    QVERIFY(org.addBookToCategory(child, b1));
    QVERIFY(org.addBookToCategory(child, b1));
    QVERIFY(org.addBookToCategory(other, b2));
    QVERIFY(!org.addBookToCategory(child, 99999));
    QCOMPARE(org.booksInCategory(child), QList<qint64>{b1});
    QCOMPARE(org.booksInCategory(other), QList<qint64>{b2});

    ShelfQuery sq;
    sq.categoryId = child;
    QCOMPARE(books.list(sq).size(), 1);
    QCOMPARE(books.list(sq).first().book.id, b1);

    QVERIFY(org.removeBookFromCategory(child, b1));
    QVERIFY(!org.removeBookFromCategory(child, b1));
    QVERIFY(org.booksInCategory(child).isEmpty());

    // 删除父分类 -> 子分类和关联级联删掉
    QVERIFY(org.deleteCategory(root));
    QVERIFY(org.listCategories().size() == 1);
    QCOMPARE(org.listCategories().first().id, other);
    QVERIFY(org.deleteCategory(other));
    QVERIFY(org.listCategories().isEmpty());
    QCOMPARE(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM book_categories")), 0);
}

void DataTests::deletingBookCascadesEverything()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    FileDao files(db);
    ChapterDao chapters(db);
    ReadingDao reading(db);
    OrganizationDao org(db);

    const qint64 bookId = books.insert(makeBook(BookType::Novel, QStringLiteral("cascade")));
    BookFile f;
    f.bookId = bookId;
    f.path = QStringLiteral("D:/c.txt");
    const qint64 fileId = files.add(f);
    Chapter c;
    c.bookId = bookId;
    c.fileId = fileId;
    c.indexNo = 0;
    const qint64 chapterId = chapters.add(c);

    ReadingProgress p;
    p.bookId = bookId;
    p.fileId = fileId;
    p.chapterId = chapterId;
    QVERIFY(reading.saveProgress(p));

    HistoryEntry h;
    h.bookId = bookId;
    h.startedAt = 1000;
    h.endedAt = 1060;
    h.durationSeconds = 60;
    QVERIFY(reading.addHistory(h) > 0);
    QVERIFY(reading.addToReadingList(bookId));

    const qint64 tagId = org.ensureTag(QStringLiteral("t"));
    QVERIFY(org.addTagToBook(bookId, tagId));
    Collection col;
    col.name = QStringLiteral("col");
    const qint64 colId = org.createCollection(col);
    QVERIFY(org.addBookToCollection(colId, bookId));
    const qint64 folderId = org.createFavoriteFolder(QStringLiteral("fav"));
    QVERIFY(org.addBookToFavoriteFolder(folderId, bookId));
    const qint64 catId = org.createCategory(QStringLiteral("cat"));
    QVERIFY(org.addBookToCategory(catId, bookId));

    QVERIFY(books.remove(bookId));

    // 依赖 books 的表全部清空
    for (const QString &table : {QStringLiteral("book_files"), QStringLiteral("chapters"),
                                 QStringLiteral("reading_progress"), QStringLiteral("reading_history"),
                                 QStringLiteral("reading_list"), QStringLiteral("book_tags"),
                                 QStringLiteral("collection_books"), QStringLiteral("favorite_books"),
                                 QStringLiteral("book_categories")}) {
        QVERIFY2(scalarInt(db, QStringLiteral("SELECT COUNT(*) FROM %1").arg(table)) == 0,
                 qPrintable(table));
    }
    // 组织本身（标签/合集/收藏夹/分类）不受影响，关系删掉但主记录还在
    QCOMPARE(org.listTags().size(), 1);
    QCOMPARE(org.listCollections().size(), 1);
    QCOMPARE(org.listFavoriteFolders().size(), 1);
    QCOMPARE(org.listCategories().size(), 1);
}

// ======================= 第 14 步：书架扩展筛选 / 排序 =======================

void DataTests::shelfExtendedFiltersAndSorts()
{
    Database db(newDbPath());
    QVERIFY(db.open());
    BookDao books(db);
    FileDao files(db);
    ReadingDao reading(db);
    OrganizationDao org(db);
    QString error;

    const qint64 a = books.insert(makeBook(BookType::Comic, QStringLiteral("Alpha")));
    Book bBook = makeBook(BookType::Comic, QStringLiteral("Beta"));
    bBook.favoriteLevel = 2;
    bBook.publishedOn = QStringLiteral("2021-07");
    const qint64 b = books.insert(bBook);
    const qint64 c = books.insert(makeBook(BookType::Novel, QStringLiteral("Gamma")));
    QVERIFY(a > 0 && b > 0 && c > 0);

    auto addFile = [&](qint64 bookId, const QString &md5, qint64 size) {
        BookFile f;
        f.bookId = bookId;
        f.path = QStringLiteral("D:/lib/%1.cbz").arg(md5);
        f.kind = FileKind::Cbz;
        f.fileSize = size;
        f.md5 = md5;
        return files.add(f, &error);
    };
    QVERIFY(addFile(a, QStringLiteral("ma"), 100) > 0);
    QVERIFY(addFile(b, QStringLiteral("mb"), 300) > 0);
    QVERIFY(addFile(c, QStringLiteral("mc"), 50) > 0);

    const qint64 tagHot = org.ensureTag(QStringLiteral("热血"), QStringLiteral("genre"), &error);
    const qint64 tagLove = org.ensureTag(QStringLiteral("恋爱"), QStringLiteral("genre"), &error);
    QVERIFY(tagHot > 0 && tagLove > 0);
    QVERIFY(org.addTagToBook(a, tagHot));
    QVERIFY(org.addTagToBook(a, tagLove));
    QVERIFY(org.addTagToBook(b, tagHot));
    QVERIFY(org.addTagToBook(c, tagLove));

    ReadingProgress pa;
    pa.bookId = a;
    pa.percent = 100.0;
    pa.finished = true;
    QVERIFY(reading.saveProgress(pa, &error));
    ReadingProgress pb;
    pb.bookId = b;
    pb.percent = 30.0;
    pb.finished = false;
    QVERIFY(reading.saveProgress(pb, &error));
    HistoryEntry h;
    h.bookId = a;
    h.startedAt = 1000;
    QVERIFY(reading.addHistory(h) > 0);
    h = HistoryEntry();
    h.bookId = b;
    h.startedAt = 2000;
    QVERIFY(reading.addHistory(h) > 0);
    h.startedAt = 3000;
    QVERIFY(reading.addHistory(h) > 0);

    const qint64 folderId = org.createFavoriteFolder(QStringLiteral("最爱"), 0, 0, &error);
    const qint64 catId = org.createCategory(QStringLiteral("少年向"), 0, 0, &error);
    QVERIFY(folderId > 0 && catId > 0);
    QVERIFY(org.addBookToFavoriteFolder(folderId, a, &error));
    QVERIFY(org.addBookToFavoriteFolder(folderId, b, &error));
    QVERIFY(org.addBookToCategory(catId, a, &error));

    auto titles = [&](const ShelfQuery &q) { return stringsOf(books.list(q, &error)); };

    ShelfQuery q;
    q.tagIds = { tagHot, tagLove };
    q.tagMatchAll = true;
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Alpha") });
    QCOMPARE(books.count(q), 1);
    q.tagMatchAll = false;
    const QStringList anyTitles = titles(q);
    QCOMPARE(anyTitles.size(), 3);
    QVERIFY(anyTitles.contains(QStringLiteral("Alpha")));
    QVERIFY(anyTitles.contains(QStringLiteral("Beta")));
    QVERIFY(anyTitles.contains(QStringLiteral("Gamma")));

    q = ShelfQuery();
    q.readState = ShelfQuery::ReadState::Unread;
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Gamma") });
    q.readState = ShelfQuery::ReadState::Reading;
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Beta") });
    q.readState = ShelfQuery::ReadState::Finished;
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Alpha") });

    q = ShelfQuery();
    q.favoriteFolderId = folderId;
    q.sort = ShelfQuery::Sort::TitleAsc;
    QCOMPARE(titles(q), (QStringList{ QStringLiteral("Alpha"), QStringLiteral("Beta") }));
    q = ShelfQuery();
    q.categoryId = catId;
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Alpha") });
    q = ShelfQuery();
    q.favoriteOnly = true;
    q.sort = ShelfQuery::Sort::TitleAsc;
    QCOMPARE(titles(q), (QStringList{ QStringLiteral("Alpha"), QStringLiteral("Beta") }));
    // 动态分类：最低收藏评分
    q = ShelfQuery();
    q.minFavoriteLevel = 2;
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Beta") });
    q.minFavoriteLevel = 3;
    QVERIFY(titles(q).isEmpty());

    // 全维度检索：出版年份 + 标签名 + 简介全文
    q = ShelfQuery();
    q.search = QStringLiteral("2021");
    QCOMPARE(titles(q), QStringList{ QStringLiteral("Beta") });
    q.search = QStringLiteral("热血");
    QCOMPARE(titles(q).size(), 2);
    QVERIFY(titles(q).contains(QStringLiteral("Alpha")));
    QVERIFY(titles(q).contains(QStringLiteral("Beta")));

    q = ShelfQuery();
    q.sort = ShelfQuery::Sort::ReadCountDesc;
    const QStringList byRead = titles(q);
    QCOMPARE(byRead.first(), QStringLiteral("Beta"));
    q.sort = ShelfQuery::Sort::FileSizeDesc;
    QCOMPARE(titles(q), (QStringList{ QStringLiteral("Beta"), QStringLiteral("Alpha"), QStringLiteral("Gamma") }));

    q = ShelfQuery();
    q.sort = ShelfQuery::Sort::FileSizeDesc;
    const QList<BookSummary> sums = books.list(q, &error);
    QVERIFY(error.isEmpty());
    QCOMPARE(sums.size(), 3);
    QCOMPARE(sums.at(0).book.title, QStringLiteral("Beta"));
    QCOMPARE(sums.at(0).readCount, 2);
    QCOMPARE(sums.at(0).totalSize, qint64(300));
    QCOMPARE(sums.at(1).readCount, 1);
    QCOMPARE(sums.at(1).totalSize, qint64(100));
    QCOMPARE(sums.at(2).readCount, 0);
    QCOMPARE(sums.at(2).totalSize, qint64(50));
}

void DataTests::shelfDefaultSettings()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString ini = dir.filePath(QStringLiteral("shelf-settings.ini"));
    {
        AppSettings s(ini);
        QCOMPARE(s.shelfDefaultSort(), QStringLiteral("updated"));
        QCOMPARE(s.shelfDefaultView(), QStringLiteral("grid"));
        QCOMPARE(s.coverExtractRule(), QStringLiteral("first"));
        QCOMPARE(s.coverExtractIndex(), 1);
        QCOMPARE(s.importAutoMetadata(), true);
        s.setImportAutoMetadata(false);
        QCOMPARE(s.importAutoMetadata(), false);
        s.setImportAutoMetadata(true);
        QCOMPARE(s.shelfSidebarCollapsed(), false);
        s.setCoverExtractRule(QStringLiteral("index"));
        s.setCoverExtractIndex(7);
        s.setCoverExtractRule(QStringLiteral("bogus"));
        QCOMPARE(s.coverExtractRule(), QStringLiteral("first"));
        s.setCoverExtractRule(QStringLiteral("manual"));
        s.setCoverExtractIndex(99999);
        QCOMPARE(s.coverExtractIndex(), 999);
        s.setShelfSidebarCollapsed(true);
        QCOMPARE(s.shelfSidebarCollapsed(), true);
        s.setShelfSidebarCollapsed(false);
        s.setShelfDefaultSort(QStringLiteral("readcount"));
        s.setShelfDefaultView(QStringLiteral("list"));
        QCOMPARE(s.shelfDefaultSort(), QStringLiteral("readcount"));
        QCOMPARE(s.shelfDefaultView(), QStringLiteral("list"));
        // 非法值回退默认
        s.setShelfDefaultSort(QStringLiteral("bogus"));
        QCOMPARE(s.shelfDefaultSort(), QStringLiteral("updated"));
        s.setShelfDefaultSort(QStringLiteral("filesize"));
        s.setShelfDefaultView(QStringLiteral("weird"));
        QCOMPARE(s.shelfDefaultView(), QStringLiteral("grid"));
        s.setShelfDefaultView(QStringLiteral("list"));
        s.sync();
    }
    {
        AppSettings s(ini);
        QCOMPARE(s.shelfDefaultSort(), QStringLiteral("filesize"));
        QCOMPARE(s.shelfDefaultView(), QStringLiteral("list"));
    }
}

// ======================= 标签目录 / AppSettings =======================

void DataTests::tagCatalogIntegrity()
{
    for (BookType type : { BookType::Comic, BookType::Novel }) {
        const QList<TagCatalog::Group> groups = TagCatalog::groupsFor(type);
        QVERIFY(!groups.isEmpty());

        QSet<QString> seen;
        int count = 0;
        for (const TagCatalog::Group &group : groups) {
            QVERIFY(!group.title.isEmpty());
            QVERIFY(!group.tags.isEmpty());
            for (const QString &tag : group.tags) {
                QVERIFY(!tag.isEmpty());
                QVERIFY2(!seen.contains(tag), qPrintable(QStringLiteral("大池内标签重复: %1").arg(tag)));
                seen.insert(tag);
                ++count;
            }
        }
        QVERIFY2(count >= 100, qPrintable(QStringLiteral("标签大池数量过少: %1").arg(count)));
        QCOMPARE(TagCatalog::allTagsFor(type).size(), count);

        const QStringList def = TagCatalog::defaultSmallPool(type);
        QVERIFY(def.size() >= 8 && def.size() <= 16);
        for (const QString &tag : def)
            QVERIFY2(seen.contains(tag), qPrintable(QStringLiteral("默认小池含大池外标签: %1").arg(tag)));
        QCOMPARE(TagCatalog::normalizeSelected(def, type), def);   // 默认小池本身按大池顺序排好

        // 归一：去重、去空、丢掉未知标签、按大池顺序输出
        const QStringList normalized = TagCatalog::normalizeSelected(
                { QStringLiteral("不存在的标签"), def.last(), def.first(), def.first(), QStringLiteral("  ") }, type);
        QCOMPARE(normalized.size(), 2);
        QVERIFY(normalized.contains(def.first()));
        QVERIFY(normalized.contains(def.last()));
    }
}

void DataTests::appSettingsDefaults()
{
    AppSettings s(m_dir.filePath(QStringLiteral("defaults.ini")));
    QCOMPARE(s.theme(), QStringLiteral("paper"));
    QCOMPARE(s.accentColor(), QColor(QStringLiteral("#9a5f2f")));
    QCOMPARE(s.uiFontSize(), 14);
    QCOMPARE(s.startupPage(), QStringLiteral("reading"));
    QCOMPARE(s.bookDetailMode(), QStringLiteral("page"));
    QCOMPARE(s.comicTagPool(), TagCatalog::defaultSmallPool(BookType::Comic));
    QCOMPARE(s.novelTagPool(), TagCatalog::defaultSmallPool(BookType::Novel));
    QVERIFY(s.comicCustomTagGroups().isEmpty());
    QVERIFY(s.novelCustomTagGroups().isEmpty());
    QCOMPARE(s.readingMode(), QStringLiteral("single"));
    QCOMPARE(s.novelFontSize(), 18);
    QVERIFY(qFuzzyCompare(s.novelLineHeight(), 1.8));
    QCOMPARE(s.preloadPages(), 4);
    QCOMPARE(s.historyLimit(), 1000);
    QCOMPARE(s.maxWindows(), 1);
    QCOMPARE(s.fileTransferRule(), QStringLiteral("copy"));
    QCOMPARE(s.zipEncoding(), QStringLiteral("auto"));
    QCOMPARE(s.privacyMode(), false);
    QVERIFY(s.libraryRoot().isEmpty());   // 还没在位置选择里确认过
    QVERIFY(!s.windowGeometry().isValid());
    QCOMPARE(s.windowMaximized(), false);

    // 读默认值不应该把默认值写进配置文件
    for (const char *key : {"appearance/theme", "appearance/fontSize", "reading/historyLimit", "ui/bookDetailMode", "ui/tagPoolComic", "ui/tagPoolNovel", "ui/tagBigPoolCustomComic", "ui/tagBigPoolCustomNovel", "window/maximized"})
        QVERIFY2(!s.contains(QString::fromLatin1(key)), key);
}

void DataTests::appSettingsClampingAndSignals()
{
    AppSettings s(m_dir.filePath(QStringLiteral("clamp.ini")));
    QSignalSpy spy(&s, &AppSettings::changed);

    // 夹取范围
    s.setUiFontSize(1);
    QCOMPARE(s.uiFontSize(), AppSettings::kMinUiFontSize);
    s.setUiFontSize(999);
    QCOMPARE(s.uiFontSize(), AppSettings::kMaxUiFontSize);

    s.setNovelFontSize(1);
    QCOMPARE(s.novelFontSize(), AppSettings::kMinNovelFontSize);
    s.setNovelFontSize(999);
    QCOMPARE(s.novelFontSize(), AppSettings::kMaxNovelFontSize);

    s.setNovelLineHeight(0.1);
    QVERIFY(qFuzzyCompare(s.novelLineHeight(), AppSettings::kMinLineHeight));
    s.setNovelLineHeight(99.0);
    QVERIFY(qFuzzyCompare(s.novelLineHeight(), AppSettings::kMaxLineHeight));

    s.setPreloadPages(0);
    QCOMPARE(s.preloadPages(), AppSettings::kMinPreloadPages);
    s.setPreloadPages(999);
    QCOMPARE(s.preloadPages(), AppSettings::kMaxPreloadPages);

    s.setHistoryLimit(10);
    QCOMPARE(s.historyLimit(), AppSettings::kMinHistoryLimit);
    s.setHistoryLimit(999999);
    QCOMPARE(s.historyLimit(), AppSettings::kMaxHistoryLimit);

    s.setMaxWindows(0);
    QCOMPARE(s.maxWindows(), AppSettings::kMinMaxWindows);
    s.setMaxWindows(99);
    QCOMPARE(s.maxWindows(), AppSettings::kMaxMaxWindows);

    // 非法枚举值走默认
    s.setStartupPage(QStringLiteral("nonsense"));
    QCOMPARE(s.startupPage(), QStringLiteral("reading"));
    s.setBookDetailMode(QStringLiteral("nonsense"));
    QCOMPARE(s.bookDetailMode(), QStringLiteral("page"));
    s.setBookDetailMode(QStringLiteral("sidebar"));
    QCOMPARE(s.bookDetailMode(), QStringLiteral("sidebar"));
    s.setBookDetailMode(QStringLiteral("popup"));
    QCOMPARE(s.bookDetailMode(), QStringLiteral("popup"));
    s.setBookDetailMode(QStringLiteral("page"));
    s.setFileTransferRule(QStringLiteral("delete"));
    QCOMPARE(s.fileTransferRule(), QStringLiteral("copy"));
    s.setFileTransferRule(QStringLiteral("MOVE"));
    QCOMPARE(s.fileTransferRule(), QStringLiteral("move"));
    s.setTheme(QStringLiteral("   "));
    QCOMPARE(s.theme(), QStringLiteral("paper"));
    s.setReadingMode(QString());
    QCOMPARE(s.readingMode(), QStringLiteral("single"));
    s.setZipEncoding(QString());
    QCOMPARE(s.zipEncoding(), QStringLiteral("auto"));

    // 信号：值变化才 emit，且带正确 key
    spy.clear();
    s.setTheme(QStringLiteral("dark"));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("appearance/theme"));
    s.setTheme(QStringLiteral("dark"));
    QCOMPARE(spy.count(), 0);

    QColor accent(QStringLiteral("#123456"));
    s.setAccentColor(accent);
    QCOMPARE(s.accentColor(), accent);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("appearance/accent"));
    s.setAccentColor(accent);
    QCOMPARE(spy.count(), 0);
    s.setAccentColor(QColor());   // 非法颜色忽略
    QCOMPARE(s.accentColor(), accent);
    QCOMPARE(spy.count(), 0);

    s.setHistoryLimit(500);
    QCOMPARE(s.historyLimit(), 500);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("reading/historyLimit"));
    s.setHistoryLimit(500);
    QCOMPARE(spy.count(), 0);

    s.setPrivacyMode(true);
    QCOMPARE(s.privacyMode(), true);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("privacy/mode"));
    s.setPrivacyMode(true);
    QCOMPARE(spy.count(), 0);

    const QRect geo(10, 20, 800, 600);
    s.setWindowGeometry(geo);
    QCOMPARE(s.windowGeometry(), geo);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("window/geometry"));
    s.setWindowMaximized(true);
    QCOMPARE(s.windowMaximized(), true);
    QCOMPARE(spy.count(), 1);

    // 标签小池：去重 / 去未知 / 按大池顺序归一；空小池与“没配置过”区分
    spy.clear();
    s.setComicTagPool({ QStringLiteral("不存在的标签"), QStringLiteral("冒险"),
                        QStringLiteral("热血"), QStringLiteral("冒险"), QStringLiteral(" ") });
    const QStringList expectedComic = TagCatalog::normalizeSelected(
            { QStringLiteral("冒险"), QStringLiteral("热血") }, BookType::Comic);
    QCOMPARE(s.comicTagPool(), expectedComic);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("ui/tagPoolComic"));
    s.setComicTagPool(expectedComic);
    QCOMPARE(spy.count(), 0);
    s.setNovelTagPool({});
    QVERIFY(s.novelTagPool().isEmpty());
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toString(), QStringLiteral("ui/tagPoolNovel"));
    s.setNovelTagPool({});
    QCOMPARE(spy.count(), 0);

    // remove：存在才 emit
    spy.clear();
    const QString key = QStringLiteral("window/maximized");
    QVERIFY(s.contains(key));
    s.remove(key);
    QVERIFY(!s.contains(key));
    QCOMPARE(spy.count(), 1);
    spy.clear();
    s.remove(key);
    QCOMPARE(spy.count(), 0);
    QCOMPARE(s.windowMaximized(), false);
}

void AppSettingsRawHelper(const QString &iniPath, const QString &key, const QVariant &value)
{
    QSettings raw(iniPath, QSettings::IniFormat);
    raw.setValue(key, value);
    raw.sync();
}

void DataTests::appSettingsPersistenceAndInvalidRawValues()
{
    const QString ini = m_dir.filePath(QStringLiteral("persist.ini"));
    {
        AppSettings s(ini);
        s.setTheme(QStringLiteral("sepia"));
        s.setAccentColor(QColor(QStringLiteral("#336699")));
        s.setUiFontSize(16);
        s.setStartupPage(QStringLiteral("shelf"));
        s.setBookDetailMode(QStringLiteral("popup"));
        s.setComicTagPool({ QStringLiteral("长篇"), QStringLiteral("热血") });
        s.setNovelTagPool({});
        s.setReadingMode(QStringLiteral("double"));
        s.setNovelFontSize(22);
        s.setNovelLineHeight(2.1);
        s.setPreloadPages(8);
        s.setHistoryLimit(2500);
        s.setMaxWindows(3);
        s.setFileTransferRule(QStringLiteral("link"));
        s.setZipEncoding(QStringLiteral("gbk"));
        s.setPrivacyMode(true);
        s.setLibraryRoot(QStringLiteral("F:/my/TestLibrary"));
        s.setWindowGeometry(QRect(100, 120, 1280, 800));
        s.setWindowMaximized(true);
        s.sync();
    }
    {
        AppSettings s(ini);
        QCOMPARE(s.theme(), QStringLiteral("sepia"));
        QCOMPARE(s.accentColor(), QColor(QStringLiteral("#336699")));
        QCOMPARE(s.uiFontSize(), 16);
        QCOMPARE(s.startupPage(), QStringLiteral("shelf"));
        QCOMPARE(s.bookDetailMode(), QStringLiteral("popup"));
        QCOMPARE(s.comicTagPool(), TagCatalog::normalizeSelected(
                     { QStringLiteral("长篇"), QStringLiteral("热血") }, BookType::Comic));
        QVERIFY(s.novelTagPool().isEmpty());
        QCOMPARE(s.readingMode(), QStringLiteral("double"));
        QCOMPARE(s.novelFontSize(), 22);
        QVERIFY(qFuzzyCompare(s.novelLineHeight(), 2.1));
        QCOMPARE(s.preloadPages(), 8);
        QCOMPARE(s.historyLimit(), 2500);
        QCOMPARE(s.maxWindows(), 3);
        QCOMPARE(s.fileTransferRule(), QStringLiteral("link"));
        QCOMPARE(s.zipEncoding(), QStringLiteral("gbk"));
        QCOMPARE(s.privacyMode(), true);
        QCOMPARE(s.libraryRoot(), QStringLiteral("F:/my/TestLibrary"));
        QCOMPARE(s.windowGeometry(), QRect(100, 120, 1280, 800));
        QCOMPARE(s.windowMaximized(), true);
    }

    // 手工写入脏数据：getter 应回退到默认值或夹到合法范围，不崩溃
    const QString dirty = m_dir.filePath(QStringLiteral("dirty.ini"));
    AppSettingsRawHelper(dirty, QStringLiteral("appearance/accent"), QStringLiteral("not-a-color"));
    AppSettingsRawHelper(dirty, QStringLiteral("appearance/fontSize"), QStringLiteral("abc"));
    AppSettingsRawHelper(dirty, QStringLiteral("startup/page"), QStringLiteral("weird"));
    AppSettingsRawHelper(dirty, QStringLiteral("ui/bookDetailMode"), QStringLiteral("bogus"));
    AppSettingsRawHelper(dirty, QStringLiteral("ui/tagPoolComic"), QStringLiteral("不存在\n热血\n热血\n  \n"));
    AppSettingsRawHelper(dirty, QStringLiteral("ui/tagPoolNovel"), QString());
    AppSettingsRawHelper(dirty, QStringLiteral("reading/novelFontSize"), 999);
    AppSettingsRawHelper(dirty, QStringLiteral("reading/novelLineHeight"), 0.01);
    AppSettingsRawHelper(dirty, QStringLiteral("reading/preloadPages"), -5);
    AppSettingsRawHelper(dirty, QStringLiteral("reading/historyLimit"), 5);
    AppSettingsRawHelper(dirty, QStringLiteral("reading/maxWindows"), 99);
    AppSettingsRawHelper(dirty, QStringLiteral("import/fileTransferRule"), QStringLiteral("explode"));

    AppSettings s(dirty);
    QCOMPARE(s.accentColor(), QColor(QStringLiteral("#9a5f2f")));
    QCOMPARE(s.uiFontSize(), 14);
    QCOMPARE(s.startupPage(), QStringLiteral("reading"));
    QCOMPARE(s.bookDetailMode(), QStringLiteral("page"));
    QCOMPARE(s.comicTagPool(), QStringList{ QStringLiteral("热血") });
    QVERIFY(s.novelTagPool().isEmpty());
    QCOMPARE(s.novelFontSize(), AppSettings::kMaxNovelFontSize);
    QVERIFY(qFuzzyCompare(s.novelLineHeight(), AppSettings::kMinLineHeight));
    QCOMPARE(s.preloadPages(), AppSettings::kMinPreloadPages);
    QCOMPARE(s.historyLimit(), AppSettings::kMinHistoryLimit);
    QCOMPARE(s.maxWindows(), AppSettings::kMaxMaxWindows);
    QCOMPARE(s.fileTransferRule(), QStringLiteral("copy"));
}

void DataTests::customTagCatalogAndSettings()
{
    const BookType comic = BookType::Comic;

    // ---------- TagCatalog：自定义分组 / 标签归一、合并、排序、序列化 ----------
    TagCatalog::Groups raw;
    {
        TagCatalog::Group g;
        g.title = QStringLiteral("我的收藏");
        g.tags = { QStringLiteral("想重看"), QStringLiteral("热血"), QStringLiteral("朋友推荐"),
                   QStringLiteral("想重看"), QStringLiteral("  "), QStringLiteral("  冷门佳作  ") };
        raw.append(g);
    }
    {
        TagCatalog::Group g;
        g.title = QStringLiteral(" 我的收藏 ");
        g.tags = { QStringLiteral("朋友推荐"), QStringLiteral("另一个") };
        raw.append(g);
    }
    {
        TagCatalog::Group g;
        g.title = QStringLiteral("题材");   // 与内置分组重名：表示往这个内置分组里追加自定义标签
        g.tags = { QStringLiteral("不该合并进内置") };
        raw.append(g);
    }
    {
        TagCatalog::Group g;
        g.title = QStringLiteral("   ");
        g.tags = { QStringLiteral("坏标签") };
        raw.append(g);
    }
    {
        TagCatalog::Group g;
        g.title = QStringLiteral("待补完");   // 允许空分组
        raw.append(g);
    }

    const TagCatalog::Groups clean = TagCatalog::normalizeCustomGroups(raw, comic);
    QCOMPARE(clean.size(), 3);
    QCOMPARE(clean.at(0).title, QStringLiteral("我的收藏"));
    QVERIFY(clean.at(0).custom);
    QCOMPARE(clean.at(0).tags, QStringList({ QStringLiteral("想重看"), QStringLiteral("朋友推荐"),
                                             QStringLiteral("冷门佳作"), QStringLiteral("另一个") }));
    // 内置分组名的条目保留下来，只装追加的自定义标签
    QCOMPARE(clean.at(1).title, QStringLiteral("题材"));
    QVERIFY(clean.at(1).custom);
    QCOMPARE(clean.at(1).tags, QStringList({ QStringLiteral("不该合并进内置") }));
    QCOMPARE(clean.at(2).title, QStringLiteral("待补完"));
    QVERIFY(clean.at(2).custom);
    QVERIFY(clean.at(2).tags.isEmpty());

    // 归一幂等
    const TagCatalog::Groups again = TagCatalog::normalizeCustomGroups(clean, comic);
    QCOMPARE(again.size(), 3);
    QCOMPARE(again.at(0).tags, clean.at(0).tags);
    QCOMPARE(again.at(1).tags, clean.at(1).tags);
    QCOMPARE(again.at(2).title, clean.at(2).title);

    // 内置分组名下的自定义标签删光后，不保留空壳；也不会把内置标签塞进自定义大池
    {
        TagCatalog::Group emptyOverlay;
        emptyOverlay.title = QStringLiteral("题材");
        emptyOverlay.tags = { QStringLiteral("热血") };
        QVERIFY(TagCatalog::normalizeCustomGroups({ emptyOverlay }, comic).isEmpty());
    }

    // 内置在前、自定义在后；挂在内置分组名下的标签合并进对应内置分组
    const int builtinGroupCount = TagCatalog::groupsFor(comic).size();
    const TagCatalog::Groups merged = TagCatalog::mergedGroupsFor(comic, clean);
    QCOMPARE(merged.size(), builtinGroupCount + 2);
    QVERIFY(!merged.first().custom);
    QVERIFY(!merged.at(0).custom);
    QVERIFY(merged.at(0).tags.contains(QStringLiteral("不该合并进内置")));
    QCOMPARE(merged.at(builtinGroupCount).title, QStringLiteral("我的收藏"));
    QVERIFY(merged.at(builtinGroupCount).custom);
    QCOMPARE(merged.last().title, QStringLiteral("待补完"));

    // 内置标签集合不受影响；合并后大池 = 内置 + 自定义（5 个标签）
    QVERIFY(!TagCatalog::allTagsFor(comic).contains(QStringLiteral("想重看")));
    QVERIFY(!TagCatalog::allTagsFor(comic).contains(QStringLiteral("不该合并进内置")));
    const QStringList all = TagCatalog::allTagsFor(comic, clean);
    QCOMPARE(all.size(), TagCatalog::allTagsFor(comic).size() + 5);
    QVERIFY(all.contains(QStringLiteral("想重看")));
    QVERIFY(all.contains(QStringLiteral("不该合并进内置")));
    QVERIFY(TagCatalog::isBuiltinTag(comic, QStringLiteral("热血")));
    QVERIFY(!TagCatalog::isBuiltinTag(comic, QStringLiteral("想重看")));
    QVERIFY(TagCatalog::isBuiltinGroup(comic, QStringLiteral("题材")));
    QVERIFY(!TagCatalog::isBuiltinGroup(comic, QStringLiteral("我的收藏")));

    // 小池归一：内置按大池顺序在前、自定义按自定义分组顺序在后；未知 / 空分组名被丢掉
    const QStringList selected = TagCatalog::normalizeSelected(
            { QStringLiteral("冷门佳作"), QStringLiteral("热血"), QStringLiteral("想重看"),
              QStringLiteral("不存在"), QStringLiteral("待补完") }, comic, clean);
    QCOMPARE(selected, QStringList({ QStringLiteral("热血"), QStringLiteral("想重看"), QStringLiteral("冷门佳作") }));

    // 序列化往返
    const QString json = TagCatalog::serializeCustomGroups(clean);
    const TagCatalog::Groups parsed = TagCatalog::deserializeCustomGroups(json, comic);
    QCOMPARE(parsed.size(), 3);
    QCOMPARE(parsed.at(0).title, QStringLiteral("我的收藏"));
    QCOMPARE(parsed.at(0).tags, clean.at(0).tags);
    QVERIFY(parsed.at(0).custom);
    QCOMPARE(parsed.at(1).title, QStringLiteral("题材"));
    QCOMPARE(parsed.at(1).tags, clean.at(1).tags);
    QCOMPARE(parsed.at(2).title, QStringLiteral("待补完"));
    QVERIFY(parsed.at(2).tags.isEmpty());

    // 非法 JSON / 脏数组
    QVERIFY(TagCatalog::deserializeCustomGroups(QStringLiteral("not json"), comic).isEmpty());
    QVERIFY(TagCatalog::deserializeCustomGroups(QStringLiteral("{}"), comic).isEmpty());
    const TagCatalog::Groups dirtyParsed = TagCatalog::deserializeCustomGroups(
            QStringLiteral(R"([{"title":"","tags":["x"]},{"title":"组A","tags":["热血","ok","ok"]},{"title":"组A","tags":["另一个"]}])"),
            comic);
    QCOMPARE(dirtyParsed.size(), 1);
    QCOMPARE(dirtyParsed.at(0).title, QStringLiteral("组A"));
    QCOMPARE(dirtyParsed.at(0).tags, QStringList({ QStringLiteral("ok"), QStringLiteral("另一个") }));

    // ---------- AppSettings：持久化、与固定小池联动、重置 ----------
    const QString ini = m_dir.filePath(QStringLiteral("custom_tags.ini"));
    {
        AppSettings s(ini);
        QVERIFY(s.comicCustomTagGroups().isEmpty());
        QVERIFY(s.novelCustomTagGroups().isEmpty());
        QVERIFY(!s.contains(QStringLiteral("ui/tagBigPoolCustomComic")));
        QVERIFY(!s.contains(QStringLiteral("ui/tagBigPoolCustomNovel")));

        // 自定义标签还没进大池时，小池归一应把它过滤掉
        s.setComicTagPool({ QStringLiteral("想重看"), QStringLiteral("热血") });
        QCOMPARE(s.comicTagPool(), QStringList({ QStringLiteral("热血") }));

        s.setComicCustomTagGroups(clean);
        QVERIFY(s.comicCustomTagGroups().size() == 3);
        QCOMPARE(s.comicCustomTagGroups().at(0).title, QStringLiteral("我的收藏"));
        QCOMPARE(s.comicTagPool(), QStringList({ QStringLiteral("热血") }));   // 加进大池不等于自动加入小池

        s.setComicTagPool({ QStringLiteral("想重看"), QStringLiteral("热血"), QStringLiteral("不存在") });
        QCOMPARE(s.comicTagPool(), QStringList({ QStringLiteral("热血"), QStringLiteral("想重看") }));

        // 小说与漫画两套互不影响
        TagCatalog::Group novelGroup;
        novelGroup.title = QStringLiteral("我的书单");
        novelGroup.tags = { QStringLiteral("慢慢看") };
        s.setNovelCustomTagGroups({ novelGroup });
        QCOMPARE(s.novelCustomTagGroups().size(), 1);
        QVERIFY(s.comicCustomTagGroups().size() == 3);
        QVERIFY(s.comicTagPool().contains(QStringLiteral("想重看")));
        s.sync();
    }
    {
        AppSettings s(ini);
        QCOMPARE(s.comicCustomTagGroups().size(), 3);
        QCOMPARE(s.comicCustomTagGroups().at(0).tags, clean.at(0).tags);
        QCOMPARE(s.comicCustomTagGroups().at(1).title, QStringLiteral("题材"));
        QCOMPARE(s.comicCustomTagGroups().at(1).tags, QStringList({ QStringLiteral("不该合并进内置") }));
        QCOMPARE(s.comicTagPool(), QStringList({ QStringLiteral("热血"), QStringLiteral("想重看") }));
        QCOMPARE(s.novelCustomTagGroups().size(), 1);
        QCOMPARE(s.novelCustomTagGroups().at(0).title, QStringLiteral("我的书单"));
        QCOMPARE(s.novelCustomTagGroups().at(0).tags, QStringList({ QStringLiteral("慢慢看") }));

        // 清空自定义大池（相当于大池「恢复默认」）：小池里的自定义标签同步剔除，内置标签保留；小说不受影响
        s.setComicCustomTagGroups({});
        QVERIFY(s.comicCustomTagGroups().isEmpty());
        QVERIFY(!s.contains(QStringLiteral("ui/tagBigPoolCustomComic")));
        QCOMPARE(s.comicTagPool(), QStringList({ QStringLiteral("热血") }));
        QCOMPARE(s.novelCustomTagGroups().size(), 1);

        // 重复清空不报错、不再写键
        s.setComicCustomTagGroups({});
        QVERIFY(!s.contains(QStringLiteral("ui/tagBigPoolCustomComic")));
    }

    // ---------- 手工写入脏 JSON：读取时自动回退 / 归一 ----------
    const QString dirty = m_dir.filePath(QStringLiteral("dirty_custom_tags.ini"));
    AppSettingsRawHelper(dirty, QStringLiteral("ui/tagBigPoolCustomComic"),
                         QStringLiteral(R"([{"title":"我的收藏","tags":["想重看","热血","想重看"]},{"title":"题材","tags":["不应出现"]},{"title":"","tags":["坏"]}])"));
    AppSettingsRawHelper(dirty, QStringLiteral("ui/tagBigPoolCustomNovel"), QStringLiteral("not json"));
    AppSettings s(dirty);
    QCOMPARE(s.comicCustomTagGroups().size(), 2);
    QCOMPARE(s.comicCustomTagGroups().at(0).title, QStringLiteral("我的收藏"));
    QCOMPARE(s.comicCustomTagGroups().at(0).tags, QStringList({ QStringLiteral("想重看") }));
    QCOMPARE(s.comicCustomTagGroups().at(1).title, QStringLiteral("题材"));
    QCOMPARE(s.comicCustomTagGroups().at(1).tags, QStringList({ QStringLiteral("不应出现") }));
    QVERIFY(s.novelCustomTagGroups().isEmpty());
}

void DataTests::appLockPasswordHashOnly()
{
    AppSettings s(m_dir.filePath(QStringLiteral("applock.ini")));
    QVERIFY(!s.hasAppPassword());
    QVERIFY(!s.verifyAppPassword(QStringLiteral("1234")));

    s.setAppPassword(QStringLiteral("mypw-1234"));
    QVERIFY(s.hasAppPassword());
    QVERIFY(s.verifyAppPassword(QStringLiteral("mypw-1234")));
    QVERIFY(!s.verifyAppPassword(QStringLiteral("mypw-12345")));
    QVERIFY(!s.verifyAppPassword(QString()));

    // 只落盘盐和哈希，不得出现明文密码
    s.sync();
    QFile f(m_dir.filePath(QStringLiteral("applock.ini")));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray body = f.readAll();
    QVERIFY(!body.contains("mypw-1234"));
    const QString salt = s.rawValue(QStringLiteral("privacy/appLockSalt")).toString();
    const QString hash = s.rawValue(QStringLiteral("privacy/appLockHash")).toString();
    QCOMPARE(salt.size(), 32);
    QCOMPARE(hash.size(), 64);

    // 重新设置密码会换新盐，旧密码失效；清除后恢复未设置
    s.setAppPassword(QStringLiteral("another-pw"));
    QVERIFY(!s.verifyAppPassword(QStringLiteral("mypw-1234")));
    QVERIFY(s.verifyAppPassword(QStringLiteral("another-pw")));
    s.clearAppPassword();
    QVERIFY(!s.hasAppPassword());
    QVERIFY(!s.verifyAppPassword(QStringLiteral("another-pw")));
}

QTEST_GUILESS_MAIN(DataTests)
#include "data_tests.moc"
