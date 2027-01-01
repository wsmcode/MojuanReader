#pragma once

#include "data/Models.h"

#include <QList>
#include <QString>

/**
 * 简介页「导出」：
 *  - Direct 直接导出：把原始文件 / 文件夹原样复制到用户选择的目录（不改变格式和内容）；
 *  - Default 默认导出：导出为便于分享的默认格式——漫画按页序打包成单文件 CBZ（原始图片字节不重新压缩），
 *    小说按章节整理成 UTF-8 文本 TXT。
 * 目标文件已存在时自动追加 (2)、(3)… 避免覆盖用户已有文件。
 */
class ExportService
{
public:
    enum class Mode { Direct, Default };

    struct Result
    {
        bool ok = false;
        QString outputPath;   // 实际写出的文件或文件夹路径
        QString message;      // 给用户看的结果说明（成功或失败原因）
    };

    Result exportBook(const Book &book, const QList<BookFile> &files, Mode mode,
                      const QString &targetPath) const;
};
