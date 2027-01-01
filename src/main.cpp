#include <QApplication>
#include <QDebug>
#include <QFont>
#include <QDir>
#include <QTimer>

#include "app/AppSettings.h"
#include "app/LibraryPaths.h"
#include "data/Database.h"
#include "ui/FramelessWindow.h"
#include "ui/HelpDialogs.h"
#include "ui/PaperDialog.h"
#include "ui/Theme.h"
#include "ui/L10n.h"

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
    // 界面语言必须在任何界面 / 弹窗创建前设置，界面静态文案统一经过 L10n::ui 转换
    L10n::setLanguage(bootSettings.uiLanguage());
    // 启动前先让全局配色生效（启动锁弹窗与主窗口共用同一套主题 / 强调色 / 字号 / 高对比度）
    Theme::configure(bootSettings.theme(), bootSettings.accentColor(),
                     bootSettings.uiFontSize(), bootSettings.privacyMode(),
                     bootSettings.highContrast());

    // 应用密码（启动锁）：已设置时先解锁；点取消 / 关闭则退出应用
    if (bootSettings.hasAppPassword()) {
        for (;;) {
            bool ok = false;
            const QString pw = PaperDialog::getPassword(
                nullptr, L10n::ui(QStringLiteral("墨卷已锁定")), L10n::ui(QStringLiteral("请输入应用密码以解锁")),
                &ok, false);
            if (!ok)
                return 0;
            if (bootSettings.verifyAppPassword(pw))
                break;
            PaperDialog::information(nullptr, L10n::ui(QStringLiteral("密码不正确")),
                                     L10n::ui(QStringLiteral("请重新输入应用密码。")));
        }
    }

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
        qWarning().noquote() << L10n::ui(QStringLiteral("打开书库数据库失败：")) << dbError;
    qInfo().noquote() << L10n::ui(QStringLiteral("书库位置：%1")).arg(libraryRoot);

    FramelessWindow window(&database, &bootSettings, libraryRoot);
    window.show();

    // 首次启动显示一次交互式新手引导；完成后记住，在设置 / 更多菜单里可重新打开
    if (!bootSettings.onboardingDone()) {
        QTimer::singleShot(320, &window, [&window, &bootSettings] {
            if (!bootSettings.onboardingDone())
                HelpDialogs::showOnboarding(&window, &bootSettings);
        });
    }

    return app.exec();
}
