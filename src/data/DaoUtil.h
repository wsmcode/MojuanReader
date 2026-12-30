#pragma once

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>

/**
 * DAO 内部共用的小工具：错误记录、当前时间、可空 id 转换。
 * 不放进业务接口，只是减少每个 DAO 里重复的几行代码。
 */
namespace DaoUtil {

inline void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

inline void setError(QString *error, const QSqlQuery &query)
{
    if (error)
        *error = query.lastError().text();
}

inline qint64 now()
{
    return QDateTime::currentSecsSinceEpoch();
}

/** id <= 0 视为“没有关联”，写库时绑成 SQL NULL（否则会触发外键约束失败） */
inline QVariant nullableId(qint64 id)
{
    return id > 0 ? QVariant(id) : QVariant();
}

/** LIKE 查询时转义 % _ \，避免用户输入的通配符打乱搜索结果 */
inline QString escapeLike(QString text)
{
    text.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
    text.replace(QLatin1Char('%'), QLatin1String("\\%"));
    text.replace(QLatin1Char('_'), QLatin1String("\\_"));
    return text;
}

/**
 * 绑定到 NOT NULL 文本列之前调用：把“空 QString”（null QString）转成非 null 的空串。
 * Qt 的 SQLite 驱动会把 null QString 当成 SQL NULL，直接写 NOT NULL 列会报约束失败。
 */
inline QString text(const QString &s)
{
    return s.isNull() ? QString(QLatin1String("")) : s;
}

} // namespace DaoUtil
