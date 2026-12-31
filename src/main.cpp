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

    // 书库目录：只有一套逻辑。
    // 用户以后在首次启动的位置选择弹窗里选定目录（AppSettings::libraryRoot）；
    // 在弹窗做出来之前，或尚未选择时，先用开发期默认目录 F:/my/MojuanReader-data。
    // 书库始终在仓库 / 软件目录之外，个人数据与软件分离。
    AppSettings bootSettings;
    QString libraryRoot = bootSettings.libraryRoot();
    if (libraryRoot.isEmpty())
        libraryRoot = LibraryPaths::defaultRoot();
    libraryRoot = QDir::cleanPath(libraryRoot);
    QDir().mkpath(libraryRoot);
    QDir().mkpath(LibraryPaths::filesDir(libraryRoot));
    QDir().mkpath(LibraryPaths::coversDir(libraryRoot));
    QDir().mkpath(LibraryPaths::logsDir(libraryRoot));

    // 打开书库数据库。
    // 第 6 步只负责“打开 + 建表/迁移”，界面暂时还不会读写它；
    // 打开失败不阻塞窗口显示，只打一条警告，方便先看到界面排查。
    Database database(LibraryPaths::databasePath(libraryRoot));
    QString dbError;
    const bool dbOpened = database.open(&dbError);
    if (!dbOpened)
        qWarning().noquote() << QStringLiteral("打开书库数据库失败：") << dbError;
    qInfo().noquote() << QStringLiteral("书库位置：%1").arg(libraryRoot);

    FramelessWindow window(&database, &bootSettings, libraryRoot);
    window.show();

    return app.exec();
}
