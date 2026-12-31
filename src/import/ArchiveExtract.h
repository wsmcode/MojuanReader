#pragma once

#include <QString>

/**
 * 统一压缩包解压入口：
 *  - ZIP / CBZ：走自己的 ZipArchive（只依赖 zlib，支持 zipEncoding 自动 / UTF-8 / GBK）
 *  - RAR / CBR / 7Z：调用本机已安装的 7-Zip（7z.exe / 7za.exe）或 WinRAR 的 UnRAR.exe
 *    （优先 7z：一个工具同时支持 RAR / 7Z；找不到 7z 时 RAR 退回 UnRAR）
 *
 * 解压目标目录必须由调用方提供；这里只负责把压缩包原样解到目录里，
 * 页序、去重、封面、入库仍走 ImportService 原有的文件夹导入链路。
 */
class ArchiveExtract
{
public:
    /** 路径扩展名是不是支持的压缩包（zip / cbz / rar / cbr / 7z） */
    static bool isArchivePath(const QString &path);
    /** 扩展名（不含点，小写）需要外部工具吗：rar / cbr / 7z 需要，zip / cbz 不需要 */
    static bool needsExternalTool(const QString &extension);
    /** 找可用的外部解压工具；返回空串表示没装 */
    static QString findExternalTool();
    /** 给人看的外部工具说明（设置页 / 错误提示用） */
    static QString externalToolHint();

    /**
     * 把压缩包解到 destDir。
     * 失败时返回 false 并把原因写进 error；加密压缩包 / 损坏压缩包 / 找不到外部工具都会失败。
     */
    static bool extractTo(const QString &archivePath, const QString &destDir,
                          const QString &zipEncoding, QString *error = nullptr);
};
