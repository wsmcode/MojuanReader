#pragma once

#include "Models.h"

#include <QList>
#include <QString>

#include <optional>

class Database;

/**
 * 条目文件 DAO：
 *  - 增删改查
 *  - findByMd5：导入时 MD5 去重
 *  - setStatus：文件丢失 / 损坏隔离标记
 */
class FileDao
{
public:
    explicit FileDao(Database &database);

    qint64 add(const BookFile &file, QString *error = nullptr);
    bool update(const BookFile &file, QString *error = nullptr);
    bool remove(qint64 id, QString *error = nullptr);
    bool setStatus(qint64 id, FileStatus status, QString *error = nullptr);

    QList<BookFile> listByBook(qint64 bookId, QString *error = nullptr) const;
    QList<BookFile> findByMd5(const QString &md5, QString *error = nullptr) const;
    std::optional<BookFile> findByPath(const QString &path, QString *error = nullptr) const;

private:
    Database &m_db;
};
