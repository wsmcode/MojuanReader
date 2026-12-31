#include "ArchiveExtract.h"

#include "ZipArchive.h"

#include <QCoreApplication>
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

/** 随软件一起分发的 7zr.exe（只支持 7z 一种格式，约 600KB，LGPL）：优先放程序目录 */
QString findBundled7zr()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    return findFirstExisting({
        appDir + QStringLiteral("/7zr.exe"),
        appDir + QStringLiteral("/tools/7zr.exe"),
    });
}

/** 完整版 7-Zip（支持 RAR；7zr 不支持 RAR，所以这里只找 7z / 7za，排除 7zr） */
QString findFull7z()
{
    const QString env = qEnvironmentVariable("MOJUAN_7Z").trimmed();
    if (!env.isEmpty() && QFileInfo::exists(env)) {
        const QString name = QFileInfo(env).fileName().toLower();
        if (name != QLatin1String("7zr.exe"))
            return QDir::cleanPath(env);
    }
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

/** 7Z 解压工具：内置 7zr → 完整版 7z → 系统 tar（部分 7z 压缩方式 tar 不支持，仅兜底） */
QString find7z()
{
    const QString bundled = findBundled7zr();
    if (!bundled.isEmpty())
        return bundled;
    const QString full = findFull7z();
    if (!full.isEmpty())
        return full;
    return QString();
}

/** Windows 自带的 bsdtar（libarchive）：支持 RAR（含 RAR5）解压，中文文件名也没问题 */
QString findSystemTar()
{
#ifdef Q_OS_WIN
    const QString root = qEnvironmentVariable("SystemRoot").trimmed();
    if (!root.isEmpty()) {
        const QString sysTar = root + QStringLiteral("/System32/tar.exe");
        if (QFileInfo::exists(sysTar))
            return QDir::cleanPath(sysTar);
    }
#endif
    return QStandardPaths::findExecutable(QStringLiteral("tar"));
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

bool run7zX(const QString &tool, const QString &archivePath, const QString &destDir, QString *error)
{
    const QStringList args = {
        QStringLiteral("x"), QStringLiteral("-y"),
        QStringLiteral("-o") + QDir::cleanPath(destDir),
        QStringLiteral("-sccUTF-8"),
        QDir::cleanPath(archivePath)
    };
    return runTool(tool, args, error);
}

bool runTarX(const QString &tar, const QString &archivePath, const QString &destDir, QString *error)
{
    const QStringList args = {
        QStringLiteral("-xf"), QDir::toNativeSeparators(QDir::cleanPath(archivePath)),
        QStringLiteral("-C"), QDir::toNativeSeparators(QDir::cleanPath(destDir))
    };
    return runTool(tar, args, error);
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
    const QString tar = findSystemTar();
    if (!tar.isEmpty())
        return tar;
    return findUnrar();
}

QString ArchiveExtract::backendStatus()
{
    const bool has7zr = !findBundled7zr().isEmpty();
    const bool hasTar = !findSystemTar().isEmpty();
    if (has7zr && hasTar)
        return QStringLiteral("内置解压已就绪（7zr + 系统 tar）");
    if (has7zr && !findFull7z().isEmpty())
        return QStringLiteral("7zr 已就绪，RAR 走本机 7-Zip");
    if (has7zr && !findUnrar().isEmpty())
        return QStringLiteral("7zr 已就绪，RAR 走 UnRAR");
    if (has7zr)
        return QStringLiteral("7Z 已就绪；RAR 缺少系统 tar");
    const bool hasFull = !findFull7z().isEmpty();
    const bool hasUnrar = !findUnrar().isEmpty();
    if (hasTar && (hasFull || hasUnrar))
        return QStringLiteral("RAR 已就绪；7Z 缺少内置 7zr");
    if (hasFull)
        return QStringLiteral("本机 7-Zip 已就绪");
    if (hasUnrar)
        return QStringLiteral("仅 UnRAR 可用（7Z 不可用）");
    return QStringLiteral("未找到可用解压工具");
}

QString ArchiveExtract::externalToolHint()
{
    return QStringLiteral("7Z 用随软件内置的 7zr.exe；RAR / CBR 用 Windows 10/11 自带的 tar.exe；本机装有 7-Zip / WinRAR 时作为后备");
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

    if (ext == QLatin1String("7z")) {
        QString lastErr;
        const QString seven = find7z();
        if (!seven.isEmpty()) {
            if (run7zX(seven, archivePath, destDir, &lastErr))
                return true;
        }
        // 兜底：系统 tar 只认部分 7z 压缩方式（如 LZMA2 可能报不支持），有就试一下
        const QString tar = findSystemTar();
        if (!tar.isEmpty()) {
            QString tarErr;
            if (runTarX(tar, archivePath, destDir, &tarErr))
                return true;
            if (lastErr.isEmpty())
                lastErr = tarErr;
        }
        setErr(error, lastErr.isEmpty()
                   ? QStringLiteral("未找到可用解压工具：7Z 需要随软件附带的 7zr.exe 或本机 7-Zip")
                   : lastErr);
        return false;
    }

    if (ext == QLatin1String("rar") || ext == QLatin1String("cbr")) {
        QString lastErr;
        // 1) 系统自带 tar（无需安装任何东西）
        const QString tar = findSystemTar();
        if (!tar.isEmpty()) {
            QString tarErr;
            if (runTarX(tar, archivePath, destDir, &tarErr))
                return true;
            lastErr = tarErr;
        }
        // 2) 本机完整版 7-Zip（7zr 不支持 RAR，这里不能用内置 7zr）
        const QString full = findFull7z();
        if (!full.isEmpty()) {
            QString sevenErr;
            if (run7zX(full, archivePath, destDir, &sevenErr))
                return true;
            if (lastErr.isEmpty())
                lastErr = sevenErr;
        }
        // 3) WinRAR 的 UnRAR
        const QString unrar = findUnrar();
        if (!unrar.isEmpty()) {
            QString destArg = QDir::toNativeSeparators(QDir::cleanPath(destDir));
            if (!destArg.endsWith(QLatin1Char('\\')) && !destArg.endsWith(QLatin1Char('/')))
                destArg += QLatin1Char('\\');
            const QStringList args = {
                QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-o+"),
                QDir::cleanPath(archivePath), destArg
            };
            QString unrarErr;
            if (runTool(unrar, args, &unrarErr))
                return true;
            if (lastErr.isEmpty())
                lastErr = unrarErr;
        }
        setErr(error, lastErr.isEmpty()
                   ? QStringLiteral("未找到可解压 RAR 的工具：需要系统 tar.exe（Windows 10/11 自带）或 7-Zip / WinRAR")
                   : lastErr);
        return false;
    }

    setErr(error, QStringLiteral("不支持的压缩包类型：%1").arg(ext));
    return false;
}
