#pragma once

#include "Models.h"

#include <QList>
#include <QString>

class Database;

/**
 * 章节 / 分卷 DAO：
 *  - 小说：整本替换章节列表（导入解析后一次写入，事务保证要么全成要么全不成）
 *  - 漫画：也可以用来存分卷 / 分话
 */
class ChapterDao
{
public:
    explicit ChapterDao(Database &database);

    qint64 add(const Chapter &chapter, QString *error = nullptr);
    bool replaceForBook(qint64 bookId, const QList<Chapter> &chapters, QString *error = nullptr);
    QList<Chapter> listByBook(qint64 bookId, QString *error = nullptr) const;
    int countByBook(qint64 bookId, QString *error = nullptr) const;

private:
    Database &m_db;
};
