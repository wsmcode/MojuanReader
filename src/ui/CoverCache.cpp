#include "CoverCache.h"

#include <QCache>
#include <QCoreApplication>
#include <QFileInfo>

namespace {

constexpr int kMaxCacheCostKb = 64 * 1024;

QCache<QString, QPixmap> &cache()
{
    static QCache<QString, QPixmap> c(kMaxCacheCostKb);
    return c;
}

// QPixmap 必须在 GUI 平台还活着时释放：挂在应用退出例程里清空静态缓存
void ensureCleanupHook()
{
    static bool installed = false;
    if (installed || !QCoreApplication::instance())
        return;
    installed = true;
    qAddPostRoutine([] { cache().clear(); });
}

QString cacheKeyFor(const QFileInfo &info)
{
    return info.absoluteFilePath()
            + QLatin1Char('|') + QString::number(info.size())
            + QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch());
}

} // namespace

namespace CoverCache {

QPixmap load(const QString &path)
{
    ensureCleanupHook();
    if (path.isEmpty())
        return QPixmap();
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return QPixmap();

    const QString key = cacheKeyFor(info);
    if (const QPixmap *hit = cache().object(key))
        return *hit;

    QPixmap pixmap(path);
    if (pixmap.isNull())
        return QPixmap();

    const qint64 bytes = qint64(pixmap.width()) * pixmap.height() * qMax(1, pixmap.depth() / 8);
    const int cost = int(qMax<qint64>(1, (bytes + 1023) / 1024));
    // 单张封面超过缓存上限一半时直接返回，不把整个缓存冲掉
    if (cost <= cache().maxCost() / 2)
        cache().insert(key, new QPixmap(pixmap), cost);
    return pixmap;
}

void clear()
{
    cache().clear();
}

int count()
{
    return cache().size();
}

qint64 costKb()
{
    return cache().totalCost();
}

} // namespace CoverCache
