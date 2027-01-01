#pragma once

#include "Models.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

class Database;

/**
 * 条目（漫画 / 小说）DAO：
 *  - insert / update / remove / findById
 *  - list：书架页 + 搜索 + 筛选 + 排序的统一查询入口（返回条目 + 阅读进度 + 文件数）
 *
 * 出错时返回 false / -1 / nullopt，并把原因写进可选参数 error（传 nullptr 表示不关心）。
 */
class BookDao
{
public:
    explicit BookDao(Database &database);

    qint64 insert(const Book &book, QString *error = nullptr);
    bool update(const Book &book, QString *error = nullptr);
    bool remove(qint64 id, QString *error = nullptr);
    std::optional<Book> findById(qint64 id, QString *error = nullptr) const;
    // 文件与元数据不符标记：level 0 清空；1 元数据不符（可忽略）；2 书名不符（不可忽略）
    bool setSourceMismatch(qint64 id, int level, const QString &path = QString(),
                           const QString &note = QString(), const QString &detail = QString(),
                           QString *error = nullptr);
    // 别名：按顺序返回；setAliases 去空去重后整体替换（用于搜索时书名 / 别名双向匹配）
    QStringList aliasesFor(qint64 bookId, QString *error = nullptr) const;
    bool setAliases(qint64 bookId, const QStringList &aliases, QString *error = nullptr);

    QList<BookSummary> list(const ShelfQuery &query = ShelfQuery(), QString *error = nullptr) const;
    int count(const ShelfQuery &query = ShelfQuery(), QString *error = nullptr) const;

private:
    Database &m_db;
};
