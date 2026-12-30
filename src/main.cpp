#include <QApplication>
#include <QFont>

#include "ui/FramelessWindow.h"

int main(int argc, char *argv[])
{
    // Qt 6 默认开启高 DPI 缩放（Per-Monitor V2），无需再手动设置属性
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MojuanReader"));
    app.setOrganizationName(QStringLiteral("Mojuan"));

    // 全局字体：中文界面统一用微软雅黑
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));

    FramelessWindow window;
    window.show();

    return app.exec();
}
