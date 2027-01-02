#pragma once

#include "data/Models.h"
#include "import/ZipArchive.h"

#include <QImage>
#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>

/**
 * 漫画页源（第 11 步阅读窗口用）：
 *  - 把书库里的一个 BookFile 统一看成“一串可读的图片页”：
 *      文件夹 -> 递归扫图片（跳过隐藏文件 / __MACOSX 等），自然排序
 *      ZIP / CBZ -> 走 ZipArchive::imageEntries()，自然排序
 *  - 页序与导入时（ImportService）完全一致，保证封面就是第 1 页
 *  - 按需读取某一页（压缩包解压单页），只读中央目录，不把整本读进内存
 *  - ComicDocument 不缓存解码后的图片；缓存 / 预加载由 ReadingWindow 负责
 */
class ComicDocument
{
public:
    bool open(const BookFile &file, const QString &zipEncoding, QString *error = nullptr);

    bool isOpen() const { return m_open; }
    int pageCount() const { return m_names.size(); }
    /** 第 index 页在源里的名字（压缩包内相对路径 / 文件夹相对路径），用于界面上显示 */
    QString pageName(int index) const { return m_names.value(index); }
    /** 解码第 index 页；失败返回空 QImage 并写入 error */
    QImage image(int index, QString *error = nullptr) const;
    /** 只读取图片头拿尺寸（卷轴模式排版用，不解码整张图）；失败返回无效 QSize */
    QSize imageSize(int index, QString *error = nullptr) const;
    /**
     * 解码第 index 页的缩略图：按 box 等比缩小（优先让 QImageReader 按目标尺寸解码，
     * 进度条悬停预览用，避免为一张小图完整解码大页）。
     * nativeSize 返回原图像素尺寸，供界面缓存页面宽高比；失败返回空图并写入 error。
     */
    QImage thumbnail(int index, const QSize &box, QSize *nativeSize = nullptr, QString *error = nullptr) const;

private:
    BookFile m_file;
    bool m_open = false;
    bool m_isFolder = false;
    QString m_dirPath;
    ZipArchive m_zip;
    QStringList m_names;                 // 显示名 / 文件夹相对路径（'/' 分隔）
    QList<ZipArchive::Entry> m_entries;  // 压缩包：与 m_names 一一对应的图片条目
};
