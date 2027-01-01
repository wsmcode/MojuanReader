#pragma once

#include "Models.h"

#include <QList>
#include <QString>

class Database;

/**
 * 多封面库 DAO（第 15 步）：
 *  - 一本书可以有多个封面（自动提取 / 手动指定 / 从漫画第 N 页提取）
 *  - 当前生效的封面仍保存在 books.cover_path；CoverDao::setActive 负责切换
 *  - 删除书籍时 book_covers 行随外键级联删除；磁盘文件由调用方清理
 */
class CoverDao
{
public:
    explicit CoverDao(Database &database);

    QList<BookCover> listByBook(qint64 bookId, QString *error = nullptr) const;
    // 追加一个封面，返回新 id（失败返回 -1）
    qint64 add(qint64 bookId, const QString &path, const QString &source = QStringLiteral("manual"),
               int pageIndex = 0, QString *error = nullptr);
    bool remove(qint64 coverId, QString *error = nullptr);
    // 把 bookId 的封面切换为 coverId（校验封面属于这本书）
    bool setActive(qint64 bookId, qint64 coverId, QString *error = nullptr);
    // 旧书库 / 首次打开简介页时：封面库为空但 books.cover_path 有图，补一条记录（不覆盖已有记录）
    bool seedAutoIfEmpty(qint64 bookId, const QString &currentCoverPath, QString *error = nullptr);

private:
    Database &m_db;
};
