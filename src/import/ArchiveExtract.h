#pragma once

#include <QString>

/**
 * 统一压缩包解压入口：
 *  - ZIP / CBZ：走自己的 ZipArchive（只依赖 zlib，支持 zipEncoding 自动 / UTF-8 / GBK）
 *  - 7Z：优先用随软件内置的 7zr.exe（third_party/7zip，构建时复制到程序目录），
 *        其次本机安装的 7-Zip（7z.exe / 7za.exe）；都没有时退回系统 tar 尝试
 *  - RAR / CBR：优先用 Windows 10/11 自带的 bsdtar（System32\tar.exe，内置支持 RAR 解压），
 *        失败再退回本机安装的 7-Zip（完整版 7z.exe，7zr 不支持 RAR）或 WinRAR 的 UnRAR.exe
 *
 * 也就是说常规 Windows 10/11 上无需额外安装任何软件即可解压 ZIP / CBZ / RAR / CBR / 7Z。
 * 解压目标目录由调用方提供；页序、去重、封面、入库仍走 ImportService 的文件夹导入链路。
 */
class ArchiveExtract
{
public:
    /** 路径扩展名是不是支持的压缩包（zip / cbz / rar / cbr / 7z） */
    static bool isArchivePath(const QString &path);
    /** 扩展名（不含点，小写）需要外部工具吗：rar / cbr / 7z 需要，zip / cbz 不需要 */
    static bool needsExternalTool(const QString &extension);
    /** 找一个可用的解压工具（内置 7zr 优先，其次本机 7-Zip / UnRAR / 系统 tar）；空串表示都没有 */
    static QString findExternalTool();
    /** 内置 / 系统能力状态，给设置页显示用，例如「内置 7zr + 系统 tar 已就绪」 */
    static QString backendStatus();
    /** 给人看的外部工具说明（设置页 / 错误提示用） */
    static QString externalToolHint();

    /**
     * 把压缩包解到 destDir。
     * 失败时返回 false 并把原因写进 error；加密压缩包 / 损坏压缩包 / 无任何可用工具都会失败。
     */
    static bool extractTo(const QString &archivePath, const QString &destDir,
                          const QString &zipEncoding, QString *error = nullptr);
};
