#include "ZipArchive.h"

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringConverter>
#include <QtEndian>
#include <QtGlobal>

#include <algorithm>
#include <cstring>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <zlib.h>

namespace {

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

quint16 readU16(const QByteArray &data, qsizetype offset)
{
    if (offset + 2 > data.size())
        return 0;
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

quint32 readU32(const QByteArray &data, qsizetype offset)
{
    if (offset + 4 > data.size())
        return 0;
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

// GBK / GB18030 解码：Windows 直接用系统代码页 936，其他平台退回 Qt 的字符串解码器
QString decodeGbk(const QByteArray &bytes)
{
#ifdef Q_OS_WIN
    if (bytes.isEmpty())
        return QString();
    const int n = MultiByteToWideChar(936, 0, bytes.constData(), int(bytes.size()), nullptr, 0);
    if (n <= 0)
        return QString::fromLocal8Bit(bytes);
    QString out;
    out.resize(n);
    MultiByteToWideChar(936, 0, bytes.constData(), int(bytes.size()),
                        reinterpret_cast<wchar_t *>(out.data()), n);
    return out;
#else
    QStringDecoder decoder("GB18030");
    return decoder.hasError() ? QString::fromLocal8Bit(bytes) : decoder.decode(bytes);
#endif
}

QString decodeEntryName(const QByteArray &raw, quint16 flags, const QString &preference)
{
    // ZIP 通用标志位 bit 11：文件名是 UTF-8
    if (flags & 0x0800)
        return QString::fromUtf8(raw);

    const QString pref = preference.trimmed().toLower();
    if (pref == QLatin1String("utf-8") || pref == QLatin1String("utf8"))
        return QString::fromUtf8(raw);
    if (pref == QLatin1String("gbk") || pref == QLatin1String("gb18030") || pref == QLatin1String("cp936"))
        return decodeGbk(raw);

    // auto：先按严格 UTF-8 解，失败再按 GBK 解（中文 Windows 压缩软件常见产出）
    QStringDecoder utf8(QStringConverter::Utf8);
    const QString asUtf8 = utf8.decode(raw);
    if (!utf8.hasError())
        return asUtf8;
    return decodeGbk(raw);
}

QString normalizedEntryName(const QByteArray &raw, quint16 flags, const QString &preference)
{
    QString name = decodeEntryName(raw, flags, preference);
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (name.startsWith(QStringLiteral("./")))
        name.remove(0, 2);
    while (name.startsWith(QLatin1Char('/')))
        name.remove(0, 1);
    return name;
}

} // namespace

bool ZipArchive::isImageName(const QString &name)
{
    const QString ext = QFileInfo(name).suffix().toLower();
    return ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")
            || ext == QLatin1String("png") || ext == QLatin1String("webp")
            || ext == QLatin1String("bmp") || ext == QLatin1String("gif");
}

bool ZipArchive::isIgnoredPath(const QString &name)
{
    const QString clean = QString(name).replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString lower = part.toLower();
        if (lower == QLatin1String("__macosx"))
            return true;
        if (lower == QLatin1String("thumbs.db") || lower == QLatin1String("desktop.ini"))
            return true;
        // 隐藏文件 / 资源分支（.DS_Store、._xxx）
        if (lower.startsWith(QLatin1Char('.')))
            return true;
    }
    return false;
}

bool ZipArchive::naturalLess(const QString &a, const QString &b)
{
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    const int cmp = collator.compare(a, b);
    if (cmp != 0)
        return cmp < 0;
    return a < b;   // 完全等价时给个稳定顺序
}

bool ZipArchive::open(const QString &filePath, const QString &encodingPreference, QString *error)
{
    m_filePath = filePath;
    m_entries.clear();

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法打开压缩包：%1").arg(file.errorString()));
        return false;
    }
    const qint64 fileSize = file.size();
    if (fileSize < 22) {
        setErr(error, QStringLiteral("文件太小，不是有效的 ZIP/CBZ"));
        return false;
    }

    // 1) 从文件末尾往前找 End Of Central Directory（最多 65557 字节：22 字节固定头 + 65535 字节注释）
    const qint64 tailSize = qMin<qint64>(fileSize, 22 + 65535);
    file.seek(fileSize - tailSize);
    const QByteArray tail = file.read(tailSize);
    qsizetype eocd = -1;
    for (qsizetype i = tail.size() - 22; i >= 0; --i) {
        if (readU32(tail, i) == 0x06054b50u) {
            const quint16 commentLen = readU16(tail, i + 20);
            if (i + 22 + commentLen == tail.size()) {
                eocd = i;
                break;
            }
        }
    }
    if (eocd < 0) {
        setErr(error, QStringLiteral("找不到 ZIP 目录结尾标记（文件可能损坏或不是 ZIP/CBZ）"));
        return false;
    }

    const quint16 diskNo = readU16(tail, eocd + 4);
    const quint16 cdDiskNo = readU16(tail, eocd + 6);
    const quint16 entriesOnDisk = readU16(tail, eocd + 8);
    const quint16 totalEntries = readU16(tail, eocd + 10);
    const quint32 cdSize = readU32(tail, eocd + 12);
    const quint32 cdOffset = readU32(tail, eocd + 16);

    if (totalEntries == 0xFFFF || cdSize == 0xFFFFFFFFu || cdOffset == 0xFFFFFFFFu) {
        setErr(error, QStringLiteral("暂不支持 ZIP64 压缩包"));
        return false;
    }
    if (diskNo != 0 || cdDiskNo != 0 || entriesOnDisk != totalEntries) {
        setErr(error, QStringLiteral("暂不支持分卷 ZIP 压缩包"));
        return false;
    }
    if (qint64(cdOffset) + qint64(cdSize) > fileSize) {
        setErr(error, QStringLiteral("ZIP 中央目录越界（文件可能损坏）"));
        return false;
    }

    // 2) 读取中央目录，逐条建立索引
    file.seek(cdOffset);
    const QByteArray cd = file.read(cdSize);
    if (cd.size() != qsizetype(cdSize)) {
        setErr(error, QStringLiteral("读取 ZIP 中央目录失败"));
        return false;
    }

    qsizetype pos = 0;
    for (int i = 0; i < totalEntries; ++i) {
        if (pos + 46 > cd.size()) {
            m_entries.clear();
            setErr(error, QStringLiteral("ZIP 中央目录条目不完整"));
            return false;
        }
        if (readU32(cd, pos) != 0x02014b50u) {
            m_entries.clear();
            setErr(error, QStringLiteral("ZIP 中央目录标记错误"));
            return false;
        }
        const quint16 flags = readU16(cd, pos + 8);
        const quint16 method = readU16(cd, pos + 10);
        const quint32 crc = readU32(cd, pos + 16);
        const quint32 compSize = readU32(cd, pos + 20);
        const quint32 uncompSize = readU32(cd, pos + 24);
        const quint16 nameLen = readU16(cd, pos + 28);
        const quint16 extraLen = readU16(cd, pos + 30);
        const quint16 commentLen = readU16(cd, pos + 32);
        const quint32 localOffset = readU32(cd, pos + 42);
        if (pos + 46 + nameLen + extraLen + commentLen > cd.size()) {
            m_entries.clear();
            setErr(error, QStringLiteral("ZIP 中央目录条目长度异常"));
            return false;
        }

        const QByteArray rawName = cd.mid(pos + 46, nameLen);
        const QString name = normalizedEntryName(rawName, flags, encodingPreference);
        pos += 46 + nameLen + extraLen + commentLen;

        if (name.isEmpty() || name.endsWith(QLatin1Char('/')))
            continue;   // 目录条目不参与漫画页面

        Entry e;
        e.name = name;
        e.method = method;
        e.crc = crc;
        e.compressedSize = compSize;
        e.uncompressedSize = uncompSize;
        e.localHeaderOffset = localOffset;
        e.encrypted = (flags & 0x0001) != 0;
        m_entries.append(e);
    }

    return true;
}

bool ZipArchive::hasNestedArchive() const
{
    for (const Entry &e : m_entries) {
        if (isIgnoredPath(e.name))
            continue;
        const QString lower = e.name.toLower();
        if (lower.endsWith(QLatin1String(".zip")) || lower.endsWith(QLatin1String(".cbz"))
                || lower.endsWith(QLatin1String(".rar")) || lower.endsWith(QLatin1String(".cbr"))
                || lower.endsWith(QLatin1String(".7z")))
            return true;
    }
    return false;
}

bool ZipArchive::extractAll(const QString &destDir, QString *error) const
{
    const QDir base(destDir);
    if (!QDir().mkpath(destDir)) {
        setErr(error, QStringLiteral("无法创建解压目录：%1").arg(QDir::toNativeSeparators(destDir)));
        return false;
    }
    for (const Entry &e : m_entries) {
        if (isIgnoredPath(e.name))
            continue;
        // 防路径穿越：逐段检查，不允许 ".." / 空段 / 带盘符冒号的段
        const QStringList parts = e.name.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        bool safe = !parts.isEmpty();
        for (const QString &part : parts) {
            if (part == QLatin1String(".") || part == QLatin1String("..") || part.contains(QLatin1Char(':'))) {
                safe = false;
                break;
            }
        }
        if (!safe) {
            setErr(error, QStringLiteral("压缩包条目路径不安全：%1").arg(e.name));
            return false;
        }
        const QString outPath = base.filePath(parts.join(QLatin1Char('/')));
        if (!QDir().mkpath(QFileInfo(outPath).absolutePath())) {
            setErr(error, QStringLiteral("无法创建目录：%1").arg(QDir::toNativeSeparators(outPath)));
            return false;
        }
        QString readErr;
        const QByteArray bytes = read(e, 512LL * 1024 * 1024, &readErr);
        if (bytes.isEmpty() && e.uncompressedSize > 0) {
            setErr(error, readErr.isEmpty() ? QStringLiteral("解压失败：%1").arg(e.name) : readErr);
            return false;
        }
        QFile out(outPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            setErr(error, QStringLiteral("无法写入：%1（%2）").arg(QDir::toNativeSeparators(outPath), out.errorString()));
            return false;
        }
        if (out.write(bytes) != bytes.size()) {
            setErr(error, QStringLiteral("写入失败：%1").arg(QDir::toNativeSeparators(outPath)));
            return false;
        }
    }
    return true;
}

QList<ZipArchive::Entry> ZipArchive::imageEntries() const
{
    QList<Entry> images;
    for (const Entry &e : m_entries) {
        if (isIgnoredPath(e.name))
            continue;
        if (!isImageName(e.name))
            continue;
        images.append(e);
    }
    std::sort(images.begin(), images.end(), [](const Entry &a, const Entry &b) {
        return naturalLess(a.name, b.name);
    });
    return images;
}

QByteArray ZipArchive::read(const Entry &entry, qint64 maxBytes, QString *error) const
{
    if (entry.encrypted) {
        setErr(error, QStringLiteral("暂不支持加密的 ZIP 条目：%1").arg(entry.name));
        return {};
    }
    if (entry.method != 0 && entry.method != 8) {
        setErr(error, QStringLiteral("不支持的 ZIP 压缩方式（%1）：%2").arg(entry.method).arg(entry.name));
        return {};
    }
    if (entry.uncompressedSize < 0 || entry.uncompressedSize > maxBytes) {
        setErr(error, QStringLiteral("条目解压后过大，已拒绝：%1").arg(entry.name));
        return {};
    }
    if (entry.compressedSize < 0) {
        setErr(error, QStringLiteral("条目压缩大小异常：%1").arg(entry.name));
        return {};
    }

    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法打开压缩包：%1").arg(file.errorString()));
        return {};
    }
    if (!file.seek(entry.localHeaderOffset)) {
        setErr(error, QStringLiteral("ZIP 本地文件头偏移无效：%1").arg(entry.name));
        return {};
    }
    const QByteArray local = file.read(30);
    if (local.size() != 30 || readU32(local, 0) != 0x04034b50u) {
        setErr(error, QStringLiteral("ZIP 本地文件头损坏：%1").arg(entry.name));
        return {};
    }
    const quint16 localNameLen = readU16(local, 26);
    const quint16 localExtraLen = readU16(local, 28);
    const qint64 dataOffset = qint64(entry.localHeaderOffset) + 30 + localNameLen + localExtraLen;
    if (dataOffset < 0 || dataOffset + entry.compressedSize > file.size()) {
        setErr(error, QStringLiteral("ZIP 条目数据越界：%1").arg(entry.name));
        return {};
    }
    if (!file.seek(dataOffset)) {
        setErr(error, QStringLiteral("无法定位 ZIP 条目数据：%1").arg(entry.name));
        return {};
    }
    const QByteArray compressed = file.read(entry.compressedSize);
    if (compressed.size() != qsizetype(entry.compressedSize)) {
        setErr(error, QStringLiteral("读取 ZIP 条目数据失败：%1").arg(entry.name));
        return {};
    }

    QByteArray output;
    if (entry.method == 0) {
        if (entry.compressedSize != entry.uncompressedSize) {
            setErr(error, QStringLiteral("不压缩条目大小不一致：%1").arg(entry.name));
            return {};
        }
        output = compressed;
    } else {
        // method == 8：raw deflate（windowBits 取负值，不带 zlib 头）
        output.resize(int(entry.uncompressedSize));
        z_stream zs;
        std::memset(&zs, 0, sizeof(zs));
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
            setErr(error, QStringLiteral("zlib 初始化失败"));
            return {};
        }
        zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.constData()));
        zs.avail_in = uInt(compressed.size());
        zs.next_out = reinterpret_cast<Bytef *>(output.data());
        zs.avail_out = uInt(output.size());

        const int ret = inflate(&zs, Z_FINISH);
        const uLong produced = zs.total_out;
        inflateEnd(&zs);
        if (ret != Z_STREAM_END || produced != uLong(entry.uncompressedSize)) {
            setErr(error, QStringLiteral("解压失败（压缩包可能损坏）：%1").arg(entry.name));
            return {};
        }
    }

    const uLong computed = crc32(0L, reinterpret_cast<const Bytef *>(output.constData()), uInt(output.size()));
    if (computed != entry.crc) {
        setErr(error, QStringLiteral("CRC 校验失败（压缩包可能损坏）：%1").arg(entry.name));
        return {};
    }
    return output;
}
