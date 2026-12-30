#include "LibraryPaths.h"

#include <QDir>

QString LibraryPaths::defaultMainRoot()
{
    return QStringLiteral("F:/my/MojuanReader-data");
}

QString LibraryPaths::defaultTestRoot()
{
    return QStringLiteral("F:/my/MojuanReader-testdata/library");
}

QString LibraryPaths::mainRoot()
{
    const QString env = qEnvironmentVariable("MOJUAN_LIBRARY_ROOT").trimmed();
    if (!env.isEmpty())
        return QDir::cleanPath(env);
    return defaultMainRoot();
}

QString LibraryPaths::testRoot()
{
    const QString env = qEnvironmentVariable("MOJUAN_TEST_LIBRARY_ROOT").trimmed();
    if (!env.isEmpty())
        return QDir::cleanPath(env);
    return defaultTestRoot();
}

QString LibraryPaths::root(Mode mode)
{
    return mode == Mode::Test ? testRoot() : mainRoot();
}

LibraryPaths::Mode LibraryPaths::modeFromArgs(const QStringList &args)
{
    return args.contains(QString::fromLatin1(kTestFlag)) ? Mode::Test : Mode::Main;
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
