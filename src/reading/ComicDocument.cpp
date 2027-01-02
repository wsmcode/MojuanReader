#include "ComicDocument.h"

#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImageReader>

#include <algorithm>

namespace {

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

constexpr qint64 kMaxReadBytes = 256LL * 1024 * 1024;   // 单页解压上限，防异常压缩包

// QImageReader 解码缩略图：拿到原图尺寸后要求解码器直接按目标尺寸缩小；
// 个别格式不支持 scaled decode 时再对完整图做一次平滑缩小兜底。
QImage readThumb(QImageReader &reader, const QSize &box, QSize *nativeSize, QString *error)
{
    QSize native = reader.size();
    if (native.isValid() && !native.isEmpty() && box.isValid() && !box.isEmpty()
            && (native.width() > box.width() || native.height() > box.height())) {
        const QSize want = native.scaled(box, Qt::KeepAspectRatio);
        if (want.isValid() && !want.isEmpty())
            reader.setScaledSize(want);
    }
    QImage img = reader.read();
    if (img.isNull()) {
        setErr(error, reader.errorString().isEmpty() ? QStringLiteral("图片解码失败") : reader.errorString());
        return QImage();
    }
    if (!native.isValid() || native.isEmpty())
        native = img.size();
    if (nativeSize)
        *nativeSize = native;
    if (box.isValid() && !box.isEmpty()
            && (img.width() > box.width() || img.height() > box.height())) {
        img = img.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return img;
}

} // namespace

bool ComicDocument::open(const BookFile &file, const QString &zipEncoding, QString *error)
{
    m_open = false;
    m_isFolder = false;
    m_dirPath.clear();
    m_zip = ZipArchive();
    m_names.clear();
    m_entries.clear();
    m_file = file;

    if (file.path.isEmpty()) {
        setErr(error, QStringLiteral("文件记录没有路径"));
        return false;
    }

    if (file.kind == FileKind::Folder) {
        QDir dir(file.path);
        if (!dir.exists()) {
            setErr(error, QStringLiteral("文件夹不存在：%1").arg(QDir::toNativeSeparators(file.path)));
            return false;
        }
        // 与 ImportService::importFolder 一致：递归扫图片、忽略垃圾路径、按相对路径自然排序
        QStringList relPages;
        QDirIterator it(file.path, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString abs = it.next();
            const QString rel = dir.relativeFilePath(abs);
            if (ZipArchive::isIgnoredPath(rel) || !ZipArchive::isImageName(rel))
                continue;
            relPages.append(QDir::fromNativeSeparators(rel));
        }
        std::sort(relPages.begin(), relPages.end(), [](const QString &a, const QString &b) {
            return ZipArchive::naturalLess(a, b);
        });
        if (relPages.isEmpty()) {
            setErr(error, QStringLiteral("文件夹里没有可显示的图片"));
            return false;
        }
        m_dirPath = file.path;
        m_names = relPages;
        m_isFolder = true;
        m_open = true;
        return true;
    }

    if (file.kind == FileKind::Zip || file.kind == FileKind::Cbz) {
        QFileInfo info(file.path);
        if (!info.exists()) {
            setErr(error, QStringLiteral("压缩包不存在：%1").arg(QDir::toNativeSeparators(file.path)));
            return false;
        }
        QString zipErr;
        if (!m_zip.open(file.path, zipEncoding, &zipErr)) {
            setErr(error, QStringLiteral("无法打开压缩包：%1").arg(zipErr));
            return false;
        }
        m_entries = m_zip.imageEntries();
        if (m_entries.isEmpty()) {
            setErr(error, QStringLiteral("压缩包里没有可显示的图片"));
            return false;
        }
        m_names.reserve(m_entries.size());
        for (const ZipArchive::Entry &e : m_entries)
            m_names.append(e.name);
        m_open = true;
        return true;
    }

    setErr(error, QStringLiteral("该文件类型不支持漫画阅读（%1）").arg(toDbString(file.kind)));
    return false;
}

QImage ComicDocument::image(int index, QString *error) const
{
    if (!m_open || index < 0 || index >= m_names.size()) {
        setErr(error, QStringLiteral("页码超出范围"));
        return QImage();
    }
    if (m_isFolder) {
        const QString abs = QDir(m_dirPath).filePath(m_names.at(index));
        const QString fmt = QFileInfo(abs).suffix().toLower();
        if (fmt == QLatin1String("gif")) {
            // GIF 只取第一帧
            QImageReader reader(abs);
            reader.setFormat("gif");
            QImage img = reader.read();
            if (img.isNull()) {
                setErr(error, QStringLiteral("无法解码第 %1 页（%2）").arg(index + 1).arg(reader.errorString()));
                return QImage();
            }
            return img;
        }
        QImage img(abs);
        if (img.isNull()) {
            setErr(error, QStringLiteral("无法解码第 %1 页：%2").arg(index + 1).arg(QDir::toNativeSeparators(abs)));
            return QImage();
        }
        return img;
    }

    // 压缩包：单独解出这一页再解码
    QString readErr;
    const QByteArray bytes = m_zip.read(m_entries.at(index), kMaxReadBytes, &readErr);
    if (bytes.isEmpty()) {
        setErr(error, QStringLiteral("读取第 %1 页失败：%2").arg(index + 1).arg(readErr));
        return QImage();
    }
    QImage img;
    if (!img.loadFromData(bytes)) {
        setErr(error, QStringLiteral("第 %1 页不是有效的图片").arg(index + 1));
        return QImage();
    }
    return img;
}

QImage ComicDocument::thumbnail(int index, const QSize &box, QSize *nativeSize, QString *error) const
{
    if (!m_open || index < 0 || index >= m_names.size()) {
        setErr(error, QStringLiteral("页码超出范围"));
        return QImage();
    }
    if (box.isEmpty()) {
        setErr(error, QStringLiteral("缩略图尺寸无效"));
        return QImage();
    }
    if (m_isFolder) {
        const QString abs = QDir(m_dirPath).filePath(m_names.at(index));
        QImageReader reader(abs);
        const QString fmt = QFileInfo(abs).suffix().toLower();
        if (fmt == QLatin1String("gif"))
            reader.setFormat("gif");    // GIF 取第一帧
        return readThumb(reader, box, nativeSize, error);
    }

    QString readErr;
    const QByteArray bytes = m_zip.read(m_entries.at(index), kMaxReadBytes, &readErr);
    if (bytes.isEmpty()) {
        setErr(error, QStringLiteral("读取第 %1 页失败：%2").arg(index + 1).arg(readErr));
        return QImage();
    }
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法读取第 %1 页").arg(index + 1));
        return QImage();
    }
    QImageReader reader(&buffer);
    return readThumb(reader, box, nativeSize, error);
}

QSize ComicDocument::imageSize(int index, QString *error) const
{
    if (!m_open || index < 0 || index >= m_names.size()) {
        setErr(error, QStringLiteral("页码超出范围"));
        return QSize();
    }
    if (m_isFolder) {
        const QString abs = QDir(m_dirPath).filePath(m_names.at(index));
        QImageReader reader(abs);
        QSize sz = reader.size();
        if (sz.isValid() && !sz.isEmpty())
            return sz;
        // 个别格式 QImageReader::size() 拿不到尺寸，退化为整张解码
        const QImage img = image(index, error);
        return img.size();
    }

    // 压缩包：解出这一页的数据，再用 QImageReader 只读图片头
    QString readErr;
    const QByteArray bytes = m_zip.read(m_entries.at(index), kMaxReadBytes, &readErr);
    if (bytes.isEmpty()) {
        setErr(error, QStringLiteral("读取第 %1 页失败：%2").arg(index + 1).arg(readErr));
        return QSize();
    }
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法读取第 %1 页").arg(index + 1));
        return QSize();
    }
    QImageReader reader(&buffer);
    const QSize sz = reader.size();
    if (sz.isValid() && !sz.isEmpty())
        return sz;
    const QImage img = image(index, error);
    return img.size();
}
