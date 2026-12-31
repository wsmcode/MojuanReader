#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

/**
 * 极简 ZIP / CBZ 只读解析器（只依赖 zlib，不依赖 Qt 私有头文件）。
 *
 * 为什么自己写：
 *  - Qt 自带的 QZipReader 在 Qt 私有头文件里，跨版本不保证稳定；
 *  - 漫画压缩包常带中文 / 日文文件名，需要按设置里的 zipEncoding（自动 / UTF-8 / GBK）解码；
 *  - 只要够读 CBZ 就行：支持 stored(0) 和 deflate(8)，不支持加密 / 分卷 / ZIP64。
 *
 * 只读中央目录建立索引，读某一页时再按偏移取数据，不会把整本漫画一次读进内存。
 */
class ZipArchive
{
public:
    struct Entry
    {
        QString name;                 // 已解码并统一成 '/' 分隔的相对路径
        int method = 0;               // 0 = 不压缩；8 = deflate
        quint32 crc = 0;
        qint64 compressedSize = 0;
        qint64 uncompressedSize = 0;
        quint32 localHeaderOffset = 0;
        bool encrypted = false;
    };

    bool open(const QString &filePath, const QString &encodingPreference, QString *error = nullptr);
    QList<Entry> entries() const { return m_entries; }

    // 过滤出图片条目并按自然顺序排好（p2 排在 p10 前面）
    QList<Entry> imageEntries() const;

    // 读取一个条目的完整内容（解压 + CRC 校验）
    QByteArray read(const Entry &entry, qint64 maxBytes = 256LL * 1024 * 1024, QString *error = nullptr) const;

    // 把整个压缩包安全解到 destDir（用于嵌套压缩包 / RAR/7Z 统一走文件夹导入链路）：
    // 跳过垃圾路径，拒绝含 ".." 或绝对路径的条目，已存在的同名文件会被覆盖
    bool extractAll(const QString &destDir, QString *error = nullptr) const;

    // 压缩包里是否还嵌着别的压缩包（zip / cbz / rar / cbr / 7z）——嵌套导入用
    bool hasNestedArchive() const;

    // 判断相对路径是不是支持的图片，以及是不是应该忽略的垃圾路径 / 隐藏文件
    static bool isImageName(const QString &name);
    static bool isIgnoredPath(const QString &name);

    // 自然排序（数字按大小比较，忽略大小写）
    static bool naturalLess(const QString &a, const QString &b);

private:
    QString m_filePath;
    QList<Entry> m_entries;
};
