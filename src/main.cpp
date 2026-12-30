#include <QApplication>
#include <QDebug>
#include <QFont>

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

    // 打开本地书库数据库（默认在 %APPDATA%\Mojuan\MojuanReader\mojuan.db）。
    // 第 6 步只负责“打开 + 建表/迁移”，界面暂时还不会读写它；
    // 打开失败不阻塞窗口显示，只打一条警告，方便先看到界面排查。
    Database database(Database::defaultPath());
    QString dbError;
    if (!database.open(&dbError))
        qWarning().noquote() << QStringLiteral("打开书库数据库失败：") << dbError;

    FramelessWindow window;
    window.show();

    return app.exec();
}
