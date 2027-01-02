#include "ImportQueue.h"

#include "../data/Database.h"

#include <QMetaType>
#include <QThread>

ImportWorker::ImportWorker(const QStringList &paths, const QString &databasePath,
                           const QString &libraryRoot, const ImportOptions &options,
                           const QString &episodeTitle)
    : m_paths(paths)
    , m_databasePath(databasePath)
    , m_libraryRoot(libraryRoot)
    , m_options(options)
    , m_episodeTitle(episodeTitle)
{
}

void ImportWorker::run()
{
    Database database(m_databasePath);
    QString error;
    if (!database.open(&error)) {
        emit failed(QStringLiteral("打开书库失败：%1").arg(error));
        emit finished(ImportSummary());
        return;
    }

    ImportService service(database, m_libraryRoot, m_options);
    const ImportSummary summary = m_episodeTitle.isEmpty()
            ? service.importPaths(m_paths, [this](int done, int total, const QString &path) {
                  emit progress(done, total, path);
              })
            : service.importEpisodeBundle(m_episodeTitle, m_paths, [this](int done, int total, const QString &path) {
                  emit progress(done, total, path);
              });
    emit finished(summary);
}

ImportQueue::ImportQueue(const QString &databasePath, const QString &libraryRoot,
                         const ImportOptions &options, QObject *parent)
    : QObject(parent)
    , m_databasePath(databasePath)
    , m_libraryRoot(libraryRoot)
    , m_options(options)
{
    qRegisterMetaType<ImportSummary>("ImportSummary");
    qRegisterMetaType<ImportResult>("ImportResult");
}

ImportQueue::~ImportQueue()
{
    m_pending.clear();
    if (m_thread) {
        m_thread->quit();
        m_thread->wait();
    }
}

void ImportQueue::enqueue(const QStringList &paths)
{
    m_pending.append({ paths, QString() });
    if (!m_busy)
        startNext();
}

void ImportQueue::enqueueEpisodes(const QString &bookTitle, const QStringList &paths)
{
    m_pending.append({ paths, bookTitle });
    if (!m_busy)
        startNext();
}

void ImportQueue::startNext()
{
    if (m_pending.isEmpty()) {
        m_busy = false;
        emit queueIdle();
        return;
    }

    m_busy = true;
    const PendingBatch batch = m_pending.takeFirst();

    auto *thread = new QThread;
    auto *worker = new ImportWorker(batch.paths, m_databasePath, m_libraryRoot, m_options, batch.episodeTitle);
    worker->moveToThread(thread);
    m_thread = thread;

    connect(thread, &QThread::started, worker, &ImportWorker::run);
    connect(worker, &ImportWorker::progress, this, &ImportQueue::progress);
    connect(worker, &ImportWorker::failed, this, &ImportQueue::failed);
    connect(worker, &ImportWorker::finished, this, [this](const ImportSummary &summary) {
        emit batchFinished(summary);
    });
    // 线程收尾：worker / thread 自删，队列接着跑下一批（或者发 queueIdle）
    connect(worker, &ImportWorker::finished, thread, &QThread::quit);
    connect(worker, &ImportWorker::finished, worker, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this] {
        m_thread = nullptr;
        startNext();
    });
    thread->start();
}
