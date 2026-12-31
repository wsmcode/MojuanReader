#include "ArchiveExtract.h"

#include "ZipArchive.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>

namespace {

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QString findFirstExisting(const QStringList &candidates)
{
    for (const QString &c : candidates) {
        if (c.trimmed().isEmpty())
            continue;
        const QFileInfo info(c);
        if (info.exists() && info.isFile())
            return info.absoluteFilePath();
    }
    return QString();
}

QString find7z()
{
    const QString env = qEnvironmentVariable("MOJUAN_7Z").trimmed();
    if (!env.isEmpty() && QFileInfo::exists(env))
        return QDir::cleanPath(env);
    QStringList candidates;
    for (const QString &name : { QStringLiteral("7z"), QStringLiteral("7za") }) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            candidates << found;
    }
    for (const char *envName : { "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432" }) {
        const QString base = qEnvironmentVariable(envName).trimmed();
        if (!base.isEmpty())
            candidates << (base + QStringLiteral("/7-Zip/7z.exe"));
    }
    return findFirstExisting(candidates);
}

QString findUnrar()
{
    QStringList candidates;
    const QString found = QStandardPaths::findExecutable(QStringLiteral("UnRAR"));
    if (!found.isEmpty())
        candidates << found;
    for (const char *envName : { "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432" }) {
        const QString base = qEnvironmentVariable(envName).trimmed();
        if (!base.isEmpty())
            candidates << (base + QStringLiteral("/WinRAR/UnRAR.exe"));
    }
    return findFirstExisting(candidates);
}

bool runTool(const QString &program, const QStringList &args, QString *error)
{
    QProcess proc;
    proc.setProgram(program);
    proc.setArguments(args);
    proc.start();
    if (!proc.waitForStarted(10000)) {
        setErr(error, QStringLiteral("无法启动解压工具：%1").arg(QDir::toNativeSeparators(program)));
        return false;
    }
    if (!proc.waitForFinished(180000)) {
        proc.kill();
        proc.waitForFinished(3000);
        setErr(error, QStringLiteral("解压超时（压缩包可能过大或损坏）"));
        return false;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        QString detail = QString::fromLocal8Bit(proc.readAllStandardError()).trimmed();
        if (detail.isEmpty())
            detail = QString::fromLocal8Bit(proc.readAllStandardOutput()).trimmed();
        if (detail.size() > 240)
            detail = detail.right(240);
        setErr(error, detail.isEmpty()
                   ? QStringLiteral("解压工具返回错误码 %1").arg(proc.exitCode())
                   : QStringLiteral("解压失败：%1").arg(detail));
        return false;
    }
    return true;
}

} // namespace

bool ArchiveExtract::isArchivePath(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("zip") || ext == QLatin1String("cbz")
            || ext == QLatin1String("rar") || ext == QLatin1String("cbr")
            || ext == QLatin1String("7z");
}

bool ArchiveExtract::needsExternalTool(const QString &extension)
{
    const QString ext = extension.trimmed().toLower();
    return ext == QLatin1String("rar") || ext == QLatin1String("cbr") || ext == QLatin1String("7z");
}

QString ArchiveExtract::findExternalTool()
{
    const QString seven = find7z();
    if (!seven.isEmpty())
        return seven;
    return findUnrar();
}

QString ArchiveExtract::externalToolHint()
{
    return QStringLiteral("RAR / CBR / 7Z 解压需要本机装有 7-Zip（7z.exe 在 PATH 或默认安装目录）或 WinRAR（UnRAR.exe）；未安装时这几种格式会导入失败");
}

bool ArchiveExtract::extractTo(const QString &archivePath, const QString &destDir,
                               const QString &zipEncoding, QString *error)
{
    const QFileInfo info(archivePath);
    if (!info.exists()) {
        setErr(error, QStringLiteral("压缩包不存在：%1").arg(QDir::toNativeSeparators(archivePath)));
        return false;
    }
    if (!QDir().mkpath(destDir)) {
        setErr(error, QStringLiteral("无法创建临时解压目录：%1").arg(QDir::toNativeSeparators(destDir)));
        return false;
    }

    const QString ext = info.suffix().toLower();
    if (ext == QLatin1String("zip") || ext == QLatin1String("cbz")) {
        ZipArchive zip;
        QString zipErr;
        if (!zip.open(archivePath, zipEncoding, &zipErr)) {
            setErr(error, zipErr);
            return false;
        }
        return zip.extractAll(destDir, error);
    }

    if (needsExternalTool(ext)) {
        const QString seven = find7z();
        if (!seven.isEmpty()) {
            const QStringList args = {
                QStringLiteral("x"), QStringLiteral("-y"),
                QStringLiteral("-o") + QDir::cleanPath(destDir),
                QStringLiteral("-sccUTF-8"),
                QDir::cleanPath(archivePath)
            };
            if (!runTool(seven, args, error))
                return false;
            return true;
        }
        if (ext == QLatin1String("rar") || ext == QLatin1String("cbr")) {
            const QString unrar = findUnrar();
            if (!unrar.isEmpty()) {
                QString destArg = QDir::toNativeSeparators(QDir::cleanPath(destDir));
                if (!destArg.endsWith(QLatin1Char('\\')) && !destArg.endsWith(QLatin1Char('/')))
                    destArg += QLatin1Char('\\');
                const QStringList args = {
                    QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-o+"),
                    QDir::cleanPath(archivePath), destArg
                };
                if (!runTool(unrar, args, error))
                    return false;
                return true;
            }
        }
        setErr(error, QStringLiteral("未找到 7-Zip / UnRAR，无法解压 %1 文件").arg(ext.toUpper()));
        return false;
    }

    setErr(error, QStringLiteral("不支持的压缩包类型：%1").arg(ext));
    return false;
}
