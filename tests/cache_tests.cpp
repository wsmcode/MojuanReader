#include "ui/CoverCache.h"

#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

namespace {

bool writePng(const QString &path, const QColor &color, const QSize &size)
{
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    return image.save(path, "PNG");
}

} // namespace

class CacheTests : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        CoverCache::clear();
    }

    void loadCachesAndInvalidates()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString cover = tmp.filePath(QStringLiteral("cover.png"));
        QVERIFY(writePng(cover, Qt::red, QSize(120, 180)));

        const QPixmap first = CoverCache::load(cover);
        QVERIFY(!first.isNull());
        QCOMPARE(first.size(), QSize(120, 180));
        QCOMPARE(CoverCache::count(), 1);
        QVERIFY(CoverCache::costKb() > 0);

        // 第二次命中内存缓存：返回同一份底层数据，不重新解码、不新增条目
        const QPixmap second = CoverCache::load(cover);
        QVERIFY(!second.isNull());
        QCOMPARE(second.cacheKey(), first.cacheKey());
        QCOMPARE(CoverCache::count(), 1);

        // 替换封面文件后缓存键（大小 + 修改时间）变化，自动失效并读到新图
        QVERIFY(writePng(cover, Qt::blue, QSize(140, 200)));
        const QPixmap replaced = CoverCache::load(cover);
        QVERIFY(!replaced.isNull());
        QCOMPARE(replaced.size(), QSize(140, 200));
        QCOMPARE(CoverCache::count(), 2);

        CoverCache::clear();
        QCOMPARE(CoverCache::count(), 0);
        QCOMPARE(CoverCache::costKb(), qint64(0));
    }

    void missingAndInvalidFilesAreNotCached()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        QVERIFY(CoverCache::load(QString()).isNull());
        QVERIFY(CoverCache::load(tmp.filePath(QStringLiteral("missing.png"))).isNull());
        QCOMPARE(CoverCache::count(), 0);

        const QString invalid = tmp.filePath(QStringLiteral("broken.png"));
        QFile f(invalid);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not an image");
        f.close();
        QVERIFY(CoverCache::load(invalid).isNull());
        QCOMPARE(CoverCache::count(), 0);
    }
};

QTEST_MAIN(CacheTests)
#include "cache_tests.moc"
