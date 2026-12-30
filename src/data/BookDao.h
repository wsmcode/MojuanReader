#pragma once

#include "Models.h"

#include <QList>
#include <QString>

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

    QList<BookSummary> list(const ShelfQuery &query = ShelfQuery(), QString *error = nullptr) const;
    int count(const ShelfQuery &query = ShelfQuery(), QString *error = nullptr) const;

private:
    Database &m_db;
};
