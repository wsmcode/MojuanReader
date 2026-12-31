#include "LibraryPaths.h"

#include <QDir>

QString LibraryPaths::defaultRoot()
{
    return QStringLiteral("F:/my/MojuanReader-data");
}

QString LibraryPaths::databasePath(const QString &root)
{
    return QDir(root).filePath(QStringLiteral("mojuan.db"));
}

QString LibraryPaths::filesDir(const QString &root)
{
    return QDir(root).filePath(QStringLiteral("files"));
}

QString LibraryPaths::coversDir(const QString &root)
{
    return QDir(root).filePath(QStringLiteral("covers"));
}

QString LibraryPaths::logsDir(const QString &root)
{
    return QDir(root).filePath(QStringLiteral("logs"));
}
