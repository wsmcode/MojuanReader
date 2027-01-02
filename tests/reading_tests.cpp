#include <QtTest>

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include "reading/ComicDocument.h"
#include "reading/NovelDocument.h"
#include "reading/ReaderMath.h"

namespace {

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(bytes) == bytes.size();
}

QByteArray makePng(const QColor &color, const QSize &size = QSize(60, 90))
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

} // namespace

/** 第 11 步阅读内核测试：跨页分组 / 进度百分比 / TXT 解码与切章 / 漫画文件夹页序 */
class ReadingTests : public QObject
{
    Q_OBJECT

private slots:
    void spreadGrouping_data();
    void spreadGrouping();
    void spreadNavigation();
    void progressUnitsAndGrouping();
    void percentMath();
    void decodeTextVariants();
    void splitChaptersWithAndWithoutHeadings();
    void txtDocumentReadsAndSplit();
    void comicFolderNaturalOrder();
};

void ReadingTests::spreadGrouping_data()
{
    QTest::addColumn<int>("page");
    QTest::addColumn<int>("pageCount");
    QTest::addColumn<int>("first");
    QTest::addColumn<int>("second");

    // 5 页：封面单独 [0]，之后 [1,2] [3,4]
    QTest::newRow("p0 of 5") << 0 << 5 << 0 << -1;
    QTest::newRow("p1 of 5") << 1 << 5 << 1 << 2;
    QTest::newRow("p2 of 5") << 2 << 5 << 1 << 2;
    QTest::newRow("p3 of 5") << 3 << 5 << 3 << 4;
    QTest::newRow("p4 of 5") << 4 << 5 << 3 << 4;
    // 偶数页：最后一页凑不成对，单独显示
    QTest::newRow("p3 of 4") << 3 << 4 << 3 << -1;
    // 只有 2 页：封面单独，第 2 页也单独
    QTest::newRow("p0 of 2") << 0 << 2 << 0 << -1;
    QTest::newRow("p1 of 2") << 1 << 2 << 1 << -1;
    // 只有 1 页
    QTest::newRow("p0 of 1") << 0 << 1 << 0 << -1;
}

void ReadingTests::spreadGrouping()
{
    QFETCH(int, page);
    QFETCH(int, pageCount);
    QFETCH(int, first);
    QFETCH(int, second);

    const auto sp = ReaderMath::spreadForPage(page, pageCount, true);
    QCOMPARE(sp.first, first);
    QCOMPARE(sp.second, second);

    // 不把封面单独拆开的模式（coverAlone = false）：直接两两分组
    const auto plain = ReaderMath::spreadForPage(page, pageCount, false);
    QCOMPARE(plain.first, (page / 2) * 2);
    QCOMPARE(plain.second, (page / 2) * 2 + 1 < pageCount ? (page / 2) * 2 + 1 : -1);
}

void ReadingTests::spreadNavigation()
{
    // 5 页：0 -> 1 -> 3，到头停在 3
    QCOMPARE(ReaderMath::nextSpreadStart(0, 5, true), 1);
    QCOMPARE(ReaderMath::nextSpreadStart(1, 5, true), 3);
    QCOMPARE(ReaderMath::nextSpreadStart(3, 5, true), 3);
    // 往回：3 -> 1 -> 0，到头停在 0
    QCOMPARE(ReaderMath::prevSpreadStart(3, 5, true), 1);
    QCOMPARE(ReaderMath::prevSpreadStart(1, 5, true), 0);
    QCOMPARE(ReaderMath::prevSpreadStart(0, 5, true), 0);

    // 4 页：0 -> 1 -> 3（最后一跨页只有第 4 页）
    QCOMPARE(ReaderMath::nextSpreadStart(1, 4, true), 3);
    QCOMPARE(ReaderMath::nextSpreadStart(3, 4, true), 3);

    // 单页书没有下一步
    QCOMPARE(ReaderMath::nextSpreadStart(0, 1, true), 0);
    QCOMPARE(ReaderMath::prevSpreadStart(0, 1, true), 0);
}

void ReadingTests::progressUnitsAndGrouping()
{
    // 双页：5 页 = [1]、[2–3]、[4–5] 三段（封面单独一页）
    const auto fiveDouble = ReaderMath::progressUnits(5, true);
    QCOMPARE(ReaderMath::progressUnits(5, true).size(), 3);
    QCOMPARE(fiveDouble.at(0).first, 0);
    QCOMPARE(fiveDouble.at(0).second, 0);
    QCOMPARE(fiveDouble.at(1).first, 1);
    QCOMPARE(fiveDouble.at(1).second, 2);
    QCOMPARE(fiveDouble.at(2).first, 3);
    QCOMPARE(fiveDouble.at(2).second, 4);
    // 7 页双页 = 4 段；4 页双页 = [0][1,2][3] 3 段；1 页 = 1 段
    QCOMPARE(ReaderMath::progressUnits(7, true).size(), 4);
    QCOMPARE(ReaderMath::progressUnits(4, true).size(), 3);
    QCOMPARE(ReaderMath::progressUnits(1, true).size(), 1);
    // 单页 / 卷轴：一页一单元
    const auto fiveSingle = ReaderMath::progressUnits(5, false);
    QCOMPARE(fiveSingle.size(), 5);
    QCOMPARE(fiveSingle.at(4).first, 4);
    QCOMPARE(fiveSingle.at(4).second, 4);
    QVERIFY(ReaderMath::progressUnits(0, false).isEmpty());

    // 超长分集分组：100 以内一段一单元；超过 100 至少 2 单元一段
    QCOMPARE(ReaderMath::progressBlockSize(100, 885.0), 1);
    QCOMPARE(ReaderMath::progressBlockSize(101, 885.0), 2);
    QCOMPARE(ReaderMath::progressBlockSize(150, 885.0), 2);
    QCOMPARE(ReaderMath::progressBlockSize(200, 885.0), 2);
    QCOMPARE(ReaderMath::progressBlockSize(250, 885.0), 2);
    // 窗口变窄（进度条约 460px）时自动进一步合并，保证每段至少约 7px
    QCOMPARE(ReaderMath::progressBlockSize(100, 460.0), 2);
    QCOMPARE(ReaderMath::progressBlockSize(150, 460.0), 3);
    QCOMPARE(ReaderMath::progressBlockSize(200, 460.0), 4);
    QCOMPARE(ReaderMath::progressBlockSize(250, 460.0), 4);
    // 超宽窗口也不会让 >100 的分集退回一页一段
    QCOMPARE(ReaderMath::progressBlockSize(150, 1600.0), 2);
    // 很少的页数不会被合并超过总页数
    QCOMPARE(ReaderMath::progressBlockSize(3, 2000.0), 1);
    QCOMPARE(ReaderMath::progressBlockSize(0, 900.0), 1);
}

void ReadingTests::percentMath()
{
    QCOMPARE(ReaderMath::comicPercent(0, 4), 25.0);
    QCOMPARE(ReaderMath::comicPercent(3, 4), 100.0);
    QCOMPARE(ReaderMath::comicPercent(0, 0), 0.0);
    QCOMPARE(ReaderMath::comicPercent(99, 4), 100.0);   // 越界夹取

    QCOMPARE(ReaderMath::novelPercent(0, 4, 0.0), 0.0);
    QCOMPARE(ReaderMath::novelPercent(1, 4, 0.5), 37.5);
    QCOMPARE(ReaderMath::novelPercent(3, 4, 1.0), 100.0);
    QCOMPARE(ReaderMath::novelPercent(9, 4, 5.0), 100.0);
    QCOMPARE(ReaderMath::novelPercent(0, 0, 0.5), 0.0);
}

void ReadingTests::decodeTextVariants()
{
    // UTF-8 带 BOM
    const QByteArray utf8Bom = QByteArray("\xEF\xBB\xBF") + QStringLiteral("第一章 雨夜").toUtf8();
    QCOMPARE(NovelDocument::decodeText(utf8Bom), QStringLiteral("第一章 雨夜"));

    // UTF-16 LE 带 BOM
    const QString sample = QStringLiteral("Chapter 1 起点");
    QByteArray utf16;
    utf16.append("\xFF\xFE");
    for (const QChar ch : sample) {
        utf16.append(char(ch.unicode() & 0xFF));
        utf16.append(char((ch.unicode() >> 8) & 0xFF));
    }
    QCOMPARE(NovelDocument::decodeText(utf16), sample);

    // 纯 UTF-8（无 BOM）
    QCOMPARE(NovelDocument::decodeText(QStringLiteral("林深推开门。").toUtf8()), QStringLiteral("林深推开门。"));

    // GBK 兜底：“第一章” 的 GBK 字节
    const QByteArray gbk("\xB5\xDA\xD2\xBB\xD5\xC2", 6);
    QCOMPARE(NovelDocument::decodeText(gbk), QStringLiteral("第一章"));

    // 空输入
    QVERIFY(NovelDocument::decodeText(QByteArray()).isEmpty());
}

void ReadingTests::splitChaptersWithAndWithoutHeadings()
{
    // 有章节标题，且第一章前面有一段文字 -> 自动成为“前言”
    const QString text = QStringLiteral(
        "写在前面的话\r\n"
        "第一章 起点\r\n"
        "林深推开门。\r\n"
        "\r\n"
        "外面在下雨。\r\n"
        "第二章 路上\r\n"
        "他撑着伞走了很久。\r\n"
        "Chapter 3 The End\r\n"
        "天亮了。\r\n");
    QStringList titles, bodies;
    NovelDocument::splitChapters(text, &titles, &bodies);
    QCOMPARE(titles.size(), 4);
    QCOMPARE(bodies.size(), 4);
    QCOMPARE(titles.at(0), QStringLiteral("前言"));
    QCOMPARE(titles.at(1), QStringLiteral("第一章 起点"));
    QCOMPARE(titles.at(2), QStringLiteral("第二章 路上"));
    QCOMPARE(titles.at(3), QStringLiteral("Chapter 3 The End"));
    QVERIFY(bodies.at(1).contains(QStringLiteral("林深推开门")));
    QVERIFY(bodies.at(1).contains(QStringLiteral("外面在下雨")));
    QVERIFY(!bodies.at(1).contains(QStringLiteral("第二章")));

    // 没有任何标题 -> 整本一章“全文”
    QStringList t2, b2;
    NovelDocument::splitChapters(QStringLiteral("就是一段普通文字。\n第二段。"), &t2, &b2);
    QCOMPARE(t2.size(), 1);
    QCOMPARE(t2.at(0), QStringLiteral("全文"));
    QCOMPARE(b2.at(0), QStringLiteral("就是一段普通文字。\n第二段。"));

    // 只有空标题没有正文 -> 退化为整本一章
    QStringList t3, b3;
    NovelDocument::splitChapters(QStringLiteral("第一章\n第二章\n"), &t3, &b3);
    QCOMPARE(t3.size(), 1);
    QCOMPARE(t3.at(0), QStringLiteral("全文"));
}

void ReadingTests::txtDocumentReadsAndSplit()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.filePath(QStringLiteral("sample.txt"));
    const QByteArray bytes = QStringLiteral("第一章 甲\n内容甲。\n第二章 乙\n内容乙。\n").toUtf8();
    QVERIFY(writeBytes(path, bytes));

    BookFile file;
    file.kind = FileKind::Txt;
    file.path = path;

    NovelDocument doc;
    QString error;
    QVERIFY2(doc.open(file, &error), qPrintable(error));
    QCOMPARE(doc.chapterCount(), 2);
    QCOMPARE(doc.chapterTitle(0), QStringLiteral("第一章 甲"));
    QCOMPARE(doc.chapterTitle(1), QStringLiteral("第二章 乙"));
    QVERIFY(doc.chapterText(0).contains(QStringLiteral("内容甲")));
    QCOMPARE(doc.chapterCharCount(0), 4);   // “内容甲。”算上句号共 4 个非空白字符

    // 不存在的文件 / 不支持的格式
    NovelDocument bad;
    BookFile missing = file;
    missing.path = tmp.filePath(QStringLiteral("nope.txt"));
    QVERIFY(!bad.open(missing, &error));
    QVERIFY(!error.isEmpty());
    BookFile epub = file;
    epub.kind = FileKind::Epub;
    QVERIFY(!bad.open(epub, &error));
}

void ReadingTests::comicFolderNaturalOrder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dir = tmp.filePath(QStringLiteral("book"));
    QVERIFY(writeBytes(dir + QStringLiteral("/10.png"), makePng(Qt::blue)));
    QVERIFY(writeBytes(dir + QStringLiteral("/2.png"), makePng(Qt::red)));
    QVERIFY(writeBytes(dir + QStringLiteral("/1.png"), makePng(Qt::green)));
    QVERIFY(writeBytes(dir + QStringLiteral("/.hidden.png"), makePng(Qt::gray)));
    QVERIFY(writeBytes(dir + QStringLiteral("/cover.jpg"), QByteArray("not an image")));   // 排在 1.png 之前？

    BookFile file;
    file.kind = FileKind::Folder;
    file.path = dir;

    ComicDocument doc;
    QString error;
    QVERIFY2(doc.open(file, QStringLiteral("auto"), &error), qPrintable(error));
    // 自然排序：1.png < 2.png < 10.png；隐藏文件被忽略；cover.jpg 是合法扩展名也计入（按名字排最前）
    const QStringList names = { doc.pageName(0), doc.pageName(1), doc.pageName(2), doc.pageName(3) };
    QCOMPARE(names.size(), 4);
    QVERIFY(names.contains(QStringLiteral("1.png")));
    QVERIFY(names.contains(QStringLiteral("2.png")));
    QVERIFY(names.contains(QStringLiteral("10.png")));
    QVERIFY(!names.contains(QStringLiteral(".hidden.png")));
    QVERIFY(names.indexOf(QStringLiteral("1.png")) < names.indexOf(QStringLiteral("2.png")));
    QVERIFY(names.indexOf(QStringLiteral("2.png")) < names.indexOf(QStringLiteral("10.png")));

    // 读出来的图片尺寸与写入一致
    const int idx = names.indexOf(QStringLiteral("1.png"));
    const QImage img = doc.image(idx, &error);
    QVERIFY2(!img.isNull(), qPrintable(error));
    QCOMPARE(img.size(), QSize(60, 90));
    QCOMPARE(doc.imageSize(idx), QSize(60, 90));

    // 缩略图：按目标框等比缩小，同时能拿到原图尺寸供进度条预览排版
    QSize native;
    const QImage thumb = doc.thumbnail(idx, QSize(30, 45), &native, &error);
    QVERIFY2(!thumb.isNull(), qPrintable(error));
    QCOMPARE(thumb.size(), QSize(30, 45));
    QCOMPARE(native, QSize(60, 90));
    // 损坏文件返回空图并写入错误
    error.clear();
    const int badIdx = names.indexOf(QStringLiteral("cover.jpg"));
    QVERIFY(badIdx >= 0);
    QVERIFY(doc.thumbnail(badIdx, QSize(30, 45), nullptr, &error).isNull());
    QVERIFY(!error.isEmpty());
}

QTEST_MAIN(ReadingTests)
#include "reading_tests.moc"
