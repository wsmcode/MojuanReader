#pragma once

#include <QSqlDatabase>
#include <QString>
#include <QStringList>

/**
 * 数据库连接 + 建表 / 迁移入口（SQLite，Qt SQL 的 QSQLITE 驱动）。
 *
 * 职责：
 *  - 打开 / 关闭数据库，设置 PRAGMA（外键、WAL、busy_timeout 等）
 *  - 按 PRAGMA user_version 依次执行迁移脚本：当前只有 v1（全部初始表）
 *  - 对外提供 QSqlDatabase 给各个 DAO 使用
 *
 * 不负责：具体业务查询（在各 DAO 里）、应用偏好设置（在 AppSettings 里）。
 *
 * 默认数据库文件位置：LibraryPaths::databasePath(LibraryPaths::defaultRoot())
 * （开发期在 F:\my\MojuanReader-data\mojuan.db；书库目录以后由用户选择，不再默认写 C 盘 AppData）。
 */
class Database
{
public:
    static constexpr int kSchemaVersion = 10;   // v1 建表；v2 阅读模式；v3 文件不符标记；v4 书籍别名；v5 不符分级；v6 多封面库；v7 分集元数据；v8 旧合集进度改集内页号；v9 广告页标记；v10 分集有序/无序

    explicit Database(const QString &path = defaultPath(), const QString &connectionName = QString());
    ~Database();

    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool open(QString *error = nullptr);
    void close();
    bool isOpen() const;

    QSqlDatabase db() const;
    QString path() const { return m_path; }

    // 读当前数据库的 PRAGMA user_version（未打开时返回 -1）
    int schemaVersion(QString *error = nullptr) const;

    static QString defaultPath();

private:
    bool applyPragmas(QString *error);
    bool migrate(QString *error);
    static QStringList migrationV1();
    static QStringList migrationV2();
    static QStringList migrationV3();
    static QStringList migrationV4();
    static QStringList migrationV5();
    static QStringList migrationV6();
    static QStringList migrationV7();
    static QStringList migrationV9();
    static QStringList migrationV10();

    QString m_path;
    QString m_connectionName;
};
