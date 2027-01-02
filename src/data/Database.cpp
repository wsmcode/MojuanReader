#include "Database.h"

#include "app/LibraryPaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>

namespace {

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

} // namespace

Database::Database(const QString &path, const QString &connectionName)
    : m_path(path)
{
    // 每个 Database 对象用独立的连接名，这样测试可以同时开多个库、互不影响
    m_connectionName = connectionName.isEmpty()
            ? QStringLiteral("mojuan_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
            : connectionName;
}

Database::~Database()
{
    close();
}

QString Database::defaultPath()
{
    // 默认正式库路径（开发期在 F:/my/MojuanReader-data，不再默认写到 C 盘 AppData）
    return LibraryPaths::databasePath(LibraryPaths::defaultRoot());
}

bool Database::open(QString *error)
{
    if (isOpen())
        return true;

    // 文件数据库：确保所在目录存在（:memory: 不处理）
    if (m_path != QLatin1String(":memory:")) {
        const QDir dir = QFileInfo(m_path).absoluteDir();
        if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) {
            setErr(error, QStringLiteral("无法创建数据库目录: %1").arg(dir.absolutePath()));
            return false;
        }
    }

    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
        db.setDatabaseName(m_path);
        if (!db.open()) {
            setErr(error, QStringLiteral("打开数据库失败: %1").arg(db.lastError().text()));
            QSqlDatabase::removeDatabase(m_connectionName);
            return false;
        }
    }

    if (!applyPragmas(error)) {
        close();
        return false;
    }
    if (!migrate(error)) {
        close();
        return false;
    }
    return true;
}

void Database::close()
{
    if (!QSqlDatabase::contains(m_connectionName))
        return;
    {
        QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
        if (db.isOpen())
            db.close();
    }
    // QSqlDatabase 对象离开作用域后再移除连接，避免 Qt 的“connection still in use”警告
    QSqlDatabase::removeDatabase(m_connectionName);
}

bool Database::isOpen() const
{
    return QSqlDatabase::contains(m_connectionName)
            && QSqlDatabase::database(m_connectionName, false).isOpen();
}

QSqlDatabase Database::db() const
{
    return QSqlDatabase::database(m_connectionName, false);
}

bool Database::applyPragmas(QString *error)
{
    QSqlDatabase d = db();
    QSqlQuery q(d);

    // 外键约束默认关闭，必须每条连接打开；级联删除依赖它
    if (!q.exec(QStringLiteral("PRAGMA foreign_keys = ON"))) {
        setErr(error, QStringLiteral("开启外键失败: %1").arg(q.lastError().text()));
        return false;
    }
    // WAL：读写不互相阻塞，适合本地单机但后台有导入线程的场景（:memory: 会忽略，不报错）
    q.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    q.exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
    q.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));
    q.finish();
    return true;
}

int Database::schemaVersion(QString *error) const
{
    if (!isOpen()) {
        setErr(error, QStringLiteral("数据库未打开"));
        return -1;
    }
    QSqlQuery q(db());
    if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next()) {
        setErr(error, q.lastError().text());
        return -1;
    }
    return q.value(0).toInt();
}

bool Database::migrate(QString *error)
{
    QSqlDatabase d = db();
    int version = 0;
    {
        QSqlQuery q(d);
        if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next()) {
            setErr(error, QStringLiteral("读取 schema 版本失败: %1").arg(q.lastError().text()));
            return false;
        }
        version = q.value(0).toInt();
    }

    if (version > kSchemaVersion) {
        setErr(error, QStringLiteral("数据库版本 %1 高于程序支持的版本 %2，请升级程序")
               .arg(version).arg(kSchemaVersion));
        return false;
    }
    if (version == kSchemaVersion)
        return true;

    // 迁移 0 -> 1：整段建表放在一个事务里，中途失败就整体回滚
    if (version < 1) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV1();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v1 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        // PRAGMA user_version 也放在同一个事务里，和建表一起提交
        if (!q.exec(QStringLiteral("PRAGMA user_version = 1"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        if (!d.commit()) {
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(d.lastError().text()));
            d.rollback();
            return false;
        }
    }

    // 迁移 1 -> 2：新增 book_comic_modes（每本漫画单独记住 单页 / 双页 / 卷轴）
    if (version < 2) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV2();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v2 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 2"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(d.lastError().text()));
            d.rollback();
            return false;
        }
    }

    // 迁移 2 -> 3：books 增加文件与元数据不符标记（source_mismatch / 候选位置 / 候选标题）
    if (version < 3) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV3();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v3 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 3"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(d.lastError().text()));
            d.rollback();
            return false;
        }
    }

    // 迁移 3 -> 4：书籍别名表（搜索时书名与别名双向匹配）
    if (version < 4) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV4();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v4 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 4"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(d.lastError().text()));
            d.rollback();
            return false;
        }
    }
    // 迁移 4 -> 5：文件不符标记分级（1 可忽略的元数据不符 / 2 不可忽略的书名不符）与具体说明
    if (version < 5) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV5();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v5 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 5"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(d.lastError().text()));
            d.rollback();
            return false;
        }
    }

    // 迁移 5 -> 6：多封面库（自动提取 / 手动指定 / 从漫画页提取的封面都保存下来，可切换）
    if (version < 6) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV6();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v6 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 6"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(d.lastError().text()));
            d.rollback();
            return false;
        }
    }

    // 迁移 6 -> 7：chapters 增加分集独立元数据（简介 / 作者 / 原名 / 出版时间），
    // 合并为分集和拆出为独立书籍时可以原样还回去，不再丢每集简介或用书名硬拼标题
    if (version < 7) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV7();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v7 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 7"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            const QString detail = d.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(detail));
            return false;
        }
    }

    // 迁移 7 -> 8：多集漫画的旧阅读进度按整本连续页号保存（如 60 页），改成按集内页号
    if (version < 8) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        QSqlQuery rp(d);
        rp.exec(QStringLiteral(
            "SELECT book_id, file_id, page_index, page_count FROM reading_progress WHERE page_count > 0"));
        QList<QList<QVariant>> rows;
        while (rp.next()) {
            rows.append({rp.value(0), rp.value(1), rp.value(2), rp.value(3)});
        }
        rp.finish();
        bool fmtOk = true;
        for (const QList<QVariant> &row : rows) {
            const qint64 bookId = row.at(0).toLongLong();
            const qint64 fileId = row.at(1).toLongLong();
            const int oldPage = row.at(2).toInt();
            const int oldCount = row.at(3).toInt();
            QSqlQuery chapters(d);
            chapters.prepare(QStringLiteral(
                "SELECT file_id, word_count FROM chapters WHERE book_id = ? ORDER BY index_no, id"));
            chapters.addBindValue(bookId);
            if (!chapters.exec()) {
                fmtOk = false;
                break;
            }
            int total = 0;
            int ep = -1;
            int start = 0;
            int epCount = 0;
            int idx = 0;
            while (chapters.next()) {
                const int wc = chapters.value(1).toInt();
                if (chapters.value(0).toLongLong() == fileId) {
                    ep = idx;
                    start = total;
                    epCount = wc;
                }
                total += wc;
                ++idx;
            }
            if (ep < 0 || epCount <= 0 || oldCount != total || total <= epCount)
                continue;   // 单集或已经是新格式（集内页数）
            const int local = qBound(0, oldPage - start, epCount - 1);
            QSqlQuery upd(d);
            upd.prepare(QStringLiteral(
                "UPDATE reading_progress SET page_index = ?, page_count = ?, chapter_index = ? WHERE book_id = ?"));
            upd.addBindValue(local);
            upd.addBindValue(epCount);
            upd.addBindValue(ep);
            upd.addBindValue(bookId);
            if (!upd.exec()) {
                fmtOk = false;
                break;
            }
        }
        if (fmtOk && !q.exec(QStringLiteral("PRAGMA user_version = 8"))) {
            fmtOk = false;
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!fmtOk) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("迁移到 v8 失败: %1").arg(detail));
            return false;
        }
        if (!d.commit()) {
            const QString detail = d.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(detail));
            return false;
        }
    }

    // 迁移 8 -> 9：漫画广告页标记（阅读时自动跳过，可在阅读窗口标记 / 取消）
    if (version < 9) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV9();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v9 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 9"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            const QString detail = d.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(detail));
            return false;
        }
    }

    // 迁移 9 -> 10：分集排列方式（有序 / 无序；从合集系统迁入分集）
    if (version < 10) {
        if (!d.transaction()) {
            setErr(error, QStringLiteral("开始迁移事务失败: %1").arg(d.lastError().text()));
            return false;
        }
        QSqlQuery q(d);
        const QStringList statements = migrationV10();
        for (const QString &sql : statements) {
            if (!q.exec(sql)) {
                const QString detail = q.lastError().text();
                d.rollback();
                setErr(error, QStringLiteral("迁移到 v10 失败: %1\nSQL: %2").arg(detail, sql));
                return false;
            }
        }
        if (!q.exec(QStringLiteral("PRAGMA user_version = 10"))) {
            const QString detail = q.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("写入 schema 版本失败: %1").arg(detail));
            return false;
        }
        q.finish();
        if (!d.commit()) {
            const QString detail = d.lastError().text();
            d.rollback();
            setErr(error, QStringLiteral("提交迁移事务失败: %1").arg(detail));
            return false;
        }
    }

    return true;
}

QStringList Database::migrationV1()
{
    // 说明：
    //  - 所有表名 / 列名用英文，注释里写中文含义
    //  - 时间统一 Unix 秒；布尔用 INTEGER 0/1
    //  - book_id 等外键全部 ON DELETE CASCADE（删除条目时文件/进度/标签关联自动清掉）
    //  - books.source_key 预留来源标识（本地 = 'local'，以后接多平台内容源时用）
    return {
        QStringLiteral(R"SQL(
            CREATE TABLE meta (
                key   TEXT PRIMARY KEY,
                value TEXT NOT NULL
            )
        )SQL"),

        QStringLiteral(R"SQL(
            CREATE TABLE books (
                id             INTEGER PRIMARY KEY AUTOINCREMENT,
                type           TEXT    NOT NULL CHECK(type IN ('comic','novel')),
                title          TEXT    NOT NULL,
                original_title TEXT    NOT NULL DEFAULT '',
                author         TEXT    NOT NULL DEFAULT '',
                description    TEXT    NOT NULL DEFAULT '',
                cover_path     TEXT    NOT NULL DEFAULT '',
                published_on   TEXT    NOT NULL DEFAULT '',
                source_key     TEXT    NOT NULL DEFAULT 'local',
                favorite_level INTEGER NOT NULL DEFAULT 0,
                created_at     INTEGER NOT NULL,
                updated_at     INTEGER NOT NULL
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_books_type ON books(type)"),
        QStringLiteral("CREATE INDEX idx_books_title ON books(title)"),
        QStringLiteral("CREATE INDEX idx_books_updated ON books(updated_at DESC)"),

        QStringLiteral(R"SQL(
            CREATE TABLE book_files (
                id          INTEGER PRIMARY KEY AUTOINCREMENT,
                book_id     INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                path        TEXT    NOT NULL,
                kind        TEXT    NOT NULL DEFAULT 'other'
                            CHECK(kind IN ('folder','zip','cbz','txt','epub','other')),
                file_size   INTEGER NOT NULL DEFAULT 0,
                modified_at INTEGER NOT NULL DEFAULT 0,
                md5         TEXT    NOT NULL DEFAULT '',
                sort_order  INTEGER NOT NULL DEFAULT 0,
                status      TEXT    NOT NULL DEFAULT 'ok'
                            CHECK(status IN ('ok','missing','broken')),
                added_at    INTEGER NOT NULL
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_book_files_book ON book_files(book_id)"),
        QStringLiteral("CREATE INDEX idx_book_files_md5 ON book_files(md5)"),
        QStringLiteral("CREATE INDEX idx_book_files_path ON book_files(path)"),

        QStringLiteral(R"SQL(
            CREATE TABLE chapters (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                book_id    INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                file_id    INTEGER REFERENCES book_files(id) ON DELETE SET NULL,
                index_no   INTEGER NOT NULL,
                title      TEXT    NOT NULL DEFAULT '',
                word_count INTEGER NOT NULL DEFAULT 0,
                UNIQUE(book_id, index_no)
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_chapters_book ON chapters(book_id, index_no)"),

        QStringLiteral(R"SQL(
            CREATE TABLE reading_progress (
                book_id        INTEGER PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,
                file_id        INTEGER REFERENCES book_files(id) ON DELETE SET NULL,
                chapter_id     INTEGER REFERENCES chapters(id) ON DELETE SET NULL,
                page_index     INTEGER NOT NULL DEFAULT 0,
                page_count     INTEGER NOT NULL DEFAULT 0,
                chapter_index  INTEGER NOT NULL DEFAULT 0,
                position       REAL    NOT NULL DEFAULT 0.0,
                percent        REAL    NOT NULL DEFAULT 0.0,
                finished       INTEGER NOT NULL DEFAULT 0,
                updated_at     INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),

        QStringLiteral(R"SQL(
            CREATE TABLE reading_history (
                id               INTEGER PRIMARY KEY AUTOINCREMENT,
                book_id          INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                started_at       INTEGER NOT NULL,
                ended_at         INTEGER NOT NULL,
                duration_seconds INTEGER NOT NULL DEFAULT 0,
                detail           TEXT    NOT NULL DEFAULT '',
                percent          REAL    NOT NULL DEFAULT 0.0
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_history_book_time ON reading_history(book_id, started_at DESC)"),
        QStringLiteral("CREATE INDEX idx_history_time ON reading_history(started_at DESC)"),

        QStringLiteral(R"SQL(
            CREATE TABLE reading_list (
                book_id    INTEGER PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,
                sort_order INTEGER NOT NULL DEFAULT 0,
                added_at   INTEGER NOT NULL
            )
        )SQL"),

        QStringLiteral(R"SQL(
            CREATE TABLE tags (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                name       TEXT NOT NULL,
                kind       TEXT NOT NULL DEFAULT 'custom',
                created_at INTEGER NOT NULL DEFAULT 0,
                UNIQUE(name, kind)
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE book_tags (
                book_id INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                tag_id  INTEGER NOT NULL REFERENCES tags(id) ON DELETE CASCADE,
                PRIMARY KEY (book_id, tag_id)
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_book_tags_tag ON book_tags(tag_id)"),

        QStringLiteral(R"SQL(
            CREATE TABLE collections (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                name       TEXT    NOT NULL,
                kind       TEXT    NOT NULL DEFAULT 'unordered'
                           CHECK(kind IN ('unordered','ordered')),
                parent_id  INTEGER REFERENCES collections(id) ON DELETE SET NULL,
                created_at INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE collection_books (
                collection_id INTEGER NOT NULL REFERENCES collections(id) ON DELETE CASCADE,
                book_id       INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                sort_order    INTEGER NOT NULL DEFAULT 0,
                label         TEXT    NOT NULL DEFAULT '',
                PRIMARY KEY (collection_id, book_id)
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_collection_books_book ON collection_books(book_id)"),

        QStringLiteral(R"SQL(
            CREATE TABLE favorite_folders (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                parent_id  INTEGER REFERENCES favorite_folders(id) ON DELETE CASCADE,
                name       TEXT    NOT NULL,
                sort_order INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE favorite_books (
                folder_id INTEGER NOT NULL REFERENCES favorite_folders(id) ON DELETE CASCADE,
                book_id   INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                added_at  INTEGER NOT NULL,
                PRIMARY KEY (folder_id, book_id)
            )
        )SQL"),

        QStringLiteral(R"SQL(
            CREATE TABLE categories (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                parent_id  INTEGER REFERENCES categories(id) ON DELETE CASCADE,
                name       TEXT    NOT NULL,
                sort_order INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE book_categories (
                category_id INTEGER NOT NULL REFERENCES categories(id) ON DELETE CASCADE,
                book_id     INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                PRIMARY KEY (category_id, book_id)
            )
        )SQL"),
    };
}

QStringList Database::migrationV2()
{
    // v2：每本漫画的阅读模式记忆（单页 / 双页 / 卷轴）。与阅读进度分表存：
    // 清空阅读进度不会丢模式；删除条目时随外键级联删除。
    return {
        QStringLiteral(R"SQL(
            CREATE TABLE book_comic_modes (
                book_id    INTEGER PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,
                mode       TEXT    NOT NULL CHECK(mode IN ('single','double','scroll')),
                updated_at INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),
    };
}

QStringList Database::migrationV3()
{
    // v3：文件与元数据不符时标记这一本书（暂停阅读，等待用户重新选文件或确认仍使用）
    return {
        QStringLiteral("ALTER TABLE books ADD COLUMN source_mismatch INTEGER NOT NULL DEFAULT 0"),
        QStringLiteral("ALTER TABLE books ADD COLUMN source_mismatch_path TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("ALTER TABLE books ADD COLUMN source_mismatch_note TEXT NOT NULL DEFAULT ''"),
    };
}

QStringList Database::migrationV4()
{
    // v4：书名别名（搜索时书名 / 原名 / 别名双向匹配；删除条目时级联删除）
    return {
        QStringLiteral(R"SQL(
            CREATE TABLE book_aliases (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                book_id    INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                alias      TEXT    NOT NULL,
                sort_order INTEGER NOT NULL DEFAULT 0,
                created_at INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_book_aliases_book ON book_aliases(book_id)"),
        QStringLiteral("CREATE INDEX idx_book_aliases_alias ON book_aliases(alias)"),
    };
}

QStringList Database::migrationV5()
{
    // v5：source_mismatch 从布尔改为分级（0 无 / 1 可忽略的元数据不符 / 2 不可忽略的书名不符）
    // 旧版的 1 都是「书名对不上」，升级后统一改为 2（不可忽略）；新增说明列保存具体不符项
    return {
        QStringLiteral("ALTER TABLE books ADD COLUMN source_mismatch_detail TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("UPDATE books SET source_mismatch = 2 WHERE source_mismatch = 1"),
    };
}

QStringList Database::migrationV10()
{
    // v10：分集排列方式（有序 / 无序），从合集系统迁移到分集
    return {
        QStringLiteral("ALTER TABLE books ADD COLUMN episode_kind TEXT NOT NULL DEFAULT 'ordered'"),
    };
}

QStringList Database::migrationV9()
{
    // v9：广告页标记（按书籍的整本页号记录；删除书时级联清掉）
    return {
        QStringLiteral(R"SQL(
            CREATE TABLE ad_pages (
                book_id    INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                page_index INTEGER NOT NULL,
                created_at INTEGER NOT NULL DEFAULT 0,
                PRIMARY KEY (book_id, page_index)
            )
        )SQL"),
    };
}

QStringList Database::migrationV7()
{
    // v7：分集独立元数据（合并后拆出时恢复每集自己的简介 / 作者 / 原名 / 出版时间）
    return {
        QStringLiteral("ALTER TABLE chapters ADD COLUMN description TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("ALTER TABLE chapters ADD COLUMN author TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("ALTER TABLE chapters ADD COLUMN original_title TEXT NOT NULL DEFAULT ''"),
        QStringLiteral("ALTER TABLE chapters ADD COLUMN published_on TEXT NOT NULL DEFAULT ''"),
    };
}

QStringList Database::migrationV6()
{
    // v6：多封面库（一本书可保存多个封面，books.cover_path 指向当前生效的那一张）
    return {
        QStringLiteral(R"SQL(
            CREATE TABLE book_covers (
                id         INTEGER PRIMARY KEY AUTOINCREMENT,
                book_id    INTEGER NOT NULL REFERENCES books(id) ON DELETE CASCADE,
                path       TEXT    NOT NULL,
                source     TEXT    NOT NULL DEFAULT 'manual',
                page_index INTEGER NOT NULL DEFAULT 0,
                created_at INTEGER NOT NULL DEFAULT 0,
                sort_order INTEGER NOT NULL DEFAULT 0
            )
        )SQL"),
        QStringLiteral("CREATE INDEX idx_book_covers_book ON book_covers(book_id)"),
    };
}
