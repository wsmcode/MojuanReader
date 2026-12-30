#include <QApplication>
#include <QDebug>
#include <QFont>
#include <QDir>

#include "app/AppSettings.h"
#include "app/LibraryPaths.h"
#include "data/Database.h"
#include "ui/FramelessWindow.h"

int main(int argc, char *argv[])
{
    // Qt 6 默认开启高 DPI 缩放（Per-Monitor V2），无需再手动设置属性
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MojuanReader"));
    app.setOrganizationName(QStringLiteral("Mojuan"));

    // 全局字体：中文界面统一用微软雅黑
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));

    // 书库目录：支持 --test-library 切到隔离测试库。
    // 正式库位置以后由首次启动弹窗让用户确定（AppSettings::libraryRoot）；
    // 在弹窗做出来之前，未设置时先用开发期默认目录 F:/my/MojuanReader-data。
    AppSettings bootSettings;
    const LibraryPaths::Mode libraryMode = LibraryPaths::modeFromArgs(app.arguments());
    QString libraryRoot;
    if (libraryMode == LibraryPaths::Mode::Test) {
        libraryRoot = LibraryPaths::testRoot();
    } else {
        libraryRoot = bootSettings.libraryRoot();
        if (libraryRoot.isEmpty())
            libraryRoot = LibraryPaths::mainRoot();
    }
    libraryRoot = QDir::cleanPath(libraryRoot);
    QDir().mkpath(libraryRoot);
    QDir().mkpath(LibraryPaths::filesDir(libraryRoot));
    QDir().mkpath(LibraryPaths::coversDir(libraryRoot));
    QDir().mkpath(LibraryPaths::logsDir(libraryRoot));

    // 打开当前模式的书库数据库（正式库 / 测试库完全隔离）。
    // 第 6 步只负责“打开 + 建表/迁移”，界面暂时还不会读写它；
    // 打开失败不阻塞窗口显示，只打一条警告，方便先看到界面排查。
    Database database(LibraryPaths::databasePath(libraryRoot));
    QString dbError;
    const bool dbOpened = database.open(&dbError);
    if (!dbOpened)
        qWarning().noquote() << QStringLiteral("打开书库数据库失败：") << dbError;
    qInfo().noquote() << QStringLiteral("书库模式：%1，位置：%2")
                         .arg(libraryMode == LibraryPaths::Mode::Test ? QStringLiteral("测试库")
                                                                      : QStringLiteral("正式库"),
                              libraryRoot);

    FramelessWindow window;
    window.show();

    return app.exec();
}
