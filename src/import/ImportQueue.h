#pragma once

#include "ImportService.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QThread;

/**
 * 后台导入 worker：活在工作线程里，自己开一个独立的 SQLite 连接（QSqlDatabase 不能跨线程共用）。
 * 只做一件事：打开数据库 -> 跑 ImportService -> 把进度和汇总发回主线程。
 */
class ImportWorker : public QObject
{
    Q_OBJECT
public:
    ImportWorker(const QStringList &paths, const QString &databasePath,
                 const QString &libraryRoot, const ImportOptions &options,
                 const QString &episodeTitle = QString());

public slots:
    void run();

signals:
    void progress(int done, int total, const QString &currentPath);
    void finished(const ImportSummary &summary);
    void failed(const QString &error);

private:
    QStringList m_paths;
    QString m_databasePath;
    QString m_libraryRoot;
    ImportOptions m_options;
    QString m_episodeTitle;
};

/**
 * 导入队列（第 7 步的“后台队列进度”）：
 *  - enqueue() 可以连续塞多批路径；同一时间只跑一个后台线程
 *  - 每导完一个文件发 progress(done, total, path)
 *  - 一批结束发 batchFinished(summary)，队列空了再发 queueIdle()
 *  - 数据库在 worker 线程里用独立连接打开；主线程的 Database 同时只读/等 UI 刷新即可（WAL 模式支持）
 */
class ImportQueue : public QObject
{
    Q_OBJECT
public:
    explicit ImportQueue(const QString &databasePath, const QString &libraryRoot,
                         const ImportOptions &options = ImportOptions(), QObject *parent = nullptr);
    ~ImportQueue() override;

    void enqueue(const QStringList &paths);
    void enqueueEpisodes(const QString &bookTitle, const QStringList &paths);
    bool isBusy() const { return m_busy; }
    int pendingCount() const { return m_pending.size(); }

signals:
    void progress(int done, int total, const QString &currentPath);
    void batchFinished(const ImportSummary &summary);
    void queueIdle();
    void failed(const QString &error);

private:
    void startNext();

    struct PendingBatch
    {
        QStringList paths;
        QString episodeTitle;
    };
    QString m_databasePath;
    QString m_libraryRoot;
    ImportOptions m_options;
    QList<PendingBatch> m_pending;
    QThread *m_thread = nullptr;
    bool m_busy = false;
};
