#include "ComicSeries.h"

#include <QFileInfo>

bool ComicSeries::open(const QList<BookFile> &files, const QString &zipEncoding, QString *error)
{
    m_docs.clear();
    m_titles.clear();
    m_fileIds.clear();
    m_starts.clear();
    m_counts.clear();

    QString firstError;
    int epNo = 0;
    for (const BookFile &f : files) {
        if (f.status != FileStatus::Ok)
            continue;
        ComicDocument doc;
        QString err;
        if (!doc.open(f, zipEncoding, &err)) {
            if (firstError.isEmpty())
                firstError = err;
            continue;
        }
        if (doc.pageCount() <= 0) {
            if (firstError.isEmpty())
                firstError = QStringLiteral("第 %1 集没有可阅读的图片").arg(epNo + 1);
            continue;
        }
        ++epNo;
        m_docs.append(doc);
        const QFileInfo info(f.path);
        QString name = f.kind == FileKind::Folder ? info.fileName() : info.completeBaseName();
        if (name.trimmed().isEmpty())
            name = QStringLiteral("第 %1 集").arg(epNo);
        m_titles.append(name.trimmed());
        m_fileIds.append(f.id);
        m_starts.append(m_starts.isEmpty() ? 0 : m_starts.last() + m_counts.last());
        m_counts.append(doc.pageCount());
    }
    if (m_docs.isEmpty()) {
        if (error)
            *error = firstError.isEmpty() ? QStringLiteral("没有可阅读的分集文件") : firstError;
        return false;
    }
    return true;
}

int ComicSeries::episodeOfPage(int index) const
{
    if (m_docs.isEmpty())
        return -1;
    for (int ep = 0; ep < m_starts.size(); ++ep) {
        const int begin = m_starts.at(ep);
        const int end = begin + m_counts.at(ep);
        if (index >= begin && index < end)
            return ep;
    }
    return index < 0 ? 0 : m_docs.size() - 1;
}

QString ComicSeries::pageName(int index) const
{
    const int ep = episodeOfPage(index);
    if (ep < 0 || ep >= m_docs.size())
        return QString();
    return m_docs.at(ep).pageName(index - m_starts.at(ep));
}

QImage ComicSeries::image(int index, QString *error) const
{
    const int ep = episodeOfPage(index);
    if (ep < 0 || ep >= m_docs.size()) {
        if (error)
            *error = QStringLiteral("页码超出范围");
        return QImage();
    }
    return m_docs.at(ep).image(index - m_starts.at(ep), error);
}

QSize ComicSeries::imageSize(int index, QString *error) const
{
    const int ep = episodeOfPage(index);
    if (ep < 0 || ep >= m_docs.size()) {
        if (error)
            *error = QStringLiteral("页码超出范围");
        return QSize();
    }
    return m_docs.at(ep).imageSize(index - m_starts.at(ep), error);
}

QImage ComicSeries::thumbnail(int index, const QSize &box, QSize *nativeSize, QString *error) const
{
    const int ep = episodeOfPage(index);
    if (ep < 0 || ep >= m_docs.size()) {
        if (error)
            *error = QStringLiteral("页码超出范围");
        return QImage();
    }
    return m_docs.at(ep).thumbnail(index - m_starts.at(ep), box, nativeSize, error);
}
