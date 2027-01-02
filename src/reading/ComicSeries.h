#pragma once

#include "data/Models.h"
#include "reading/ComicDocument.h"

#include <QImage>
#include <QList>
#include <QSize>
#include <QString>
#include <QVector>

/**
 * 多分集漫画阅读源：
 *  - 一本书里的多个 BookFile（按 sort_order 排好）依次打开，拼成一条连续的页面序列；
 *  - 对阅读窗口暴露与 ComicDocument 相同的 pageCount / pageName / image / imageSize；
 *  - 同时记录每页属于哪一集，底部信息条可显示“第 N 集 · 集名”，保存进度时用当前集对应的 fileId。
 * 单本漫画（只有一集）同样适用，行为与原 ComicDocument 一致。
 */
class ComicSeries
{
public:
    bool open(const QList<BookFile> &files, const QString &zipEncoding, QString *error = nullptr);

    bool isOpen() const { return !m_docs.isEmpty(); }
    int pageCount() const { return m_starts.isEmpty() ? 0 : m_starts.last() + m_docs.last().pageCount(); }
    QString pageName(int index) const;
    QImage image(int index, QString *error = nullptr) const;
    QSize imageSize(int index, QString *error = nullptr) const;
    QImage thumbnail(int index, const QSize &box, QSize *nativeSize = nullptr, QString *error = nullptr) const;

    int episodeCount() const { return m_docs.size(); }
    QString episodeTitle(int episode) const { return m_titles.value(episode); }
    int episodeOfPage(int index) const;
    int firstPageOfEpisode(int episode) const { return m_starts.value(episode); }
    int episodePageCount(int episode) const { return m_counts.value(episode); }
    qint64 fileIdOfEpisode(int episode) const { return m_fileIds.value(episode); }
    /** 第 index 页所属分集对应的 BookFile id（用于保存阅读进度） */
    qint64 fileIdOfPage(int index) const { return fileIdOfEpisode(episodeOfPage(index)); }

private:
    QVector<ComicDocument> m_docs;
    QVector<QString> m_titles;
    QVector<qint64> m_fileIds;
    QVector<int> m_starts;   // 每集第一页在整本书中的页号
    QVector<int> m_counts;
};
