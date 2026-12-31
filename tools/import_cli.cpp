#include <QCoreApplication>
#include <QDir>
#include <QTextStream>
#include <QStringConverter>

#include "app/AppSettings.h"
#include "app/LibraryPaths.h"
#include "data/Database.h"
#include "import/ImportService.h"

namespace {

void printUsage(QTextStream &out)
{
    out << QStringLiteral("用法: MojuanImportTool [选项] <文件或文件夹>...\n"
                          "\n"
                          "选项:\n"
                          "  --library-root <目录>   指定书库根目录（默认读 AppSettings::libraryRoot()，否则 F:\\my\\MojuanReader-data）\n"
                          "  --copy | --move | --link  文件传输规则（默认 copy）\n"
                          "  --zip-encoding <auto|utf-8|gbk>  ZIP 文件名编码（默认 auto）\n"
                          "  --help                  显示帮助\n");
}

} // namespace

/**
 * 第 7 步导入链路的命令行入口：界面导入按钮还没接之前，用它把样本真正导进书库 / 做手工验收。
 * 使用与 GUI 相同的 AppSettings / LibraryPaths / Database / ImportService 代码路径。
 */
int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MojuanReader"));
    app.setOrganizationName(QStringLiteral("Mojuan"));

    QTextStream out(stdout);
    out.setEncoding(QStringConverter::Utf8);

    QStringList args = app.arguments();
    args.removeFirst();

    QString libraryRoot;
    ImportOptions options;
    QStringList paths;

    for (int i = 0; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            printUsage(out);
            return 0;
        }
        if (arg == QLatin1String("--library-root")) {
            if (i + 1 >= args.size()) {
                out << QStringLiteral("--library-root 缺少目录参数\n");
                return 2;
            }
            libraryRoot = args.at(++i);
            continue;
        }
        if (arg == QLatin1String("--zip-encoding")) {
            if (i + 1 >= args.size()) {
                out << QStringLiteral("--zip-encoding 缺少编码参数\n");
                return 2;
            }
            options.zipEncoding = args.at(++i);
            continue;
        }
        if (arg == QLatin1String("--copy") || arg == QLatin1String("--move") || arg == QLatin1String("--link")) {
            options.fileTransferRule = arg.mid(2);
            continue;
        }
        paths.append(arg);
    }

    if (paths.isEmpty()) {
        printUsage(out);
        return 2;
    }

    if (libraryRoot.trimmed().isEmpty()) {
        AppSettings settings;
        libraryRoot = settings.libraryRoot();
    }
    if (libraryRoot.trimmed().isEmpty())
        libraryRoot = LibraryPaths::defaultRoot();
    libraryRoot = QDir::cleanPath(QDir(libraryRoot).absolutePath());

    Database database(LibraryPaths::databasePath(libraryRoot));
    QString error;
    if (!database.open(&error)) {
        out << QStringLiteral("打开书库失败：%1\n").arg(error);
        return 1;
    }

    out << QStringLiteral("书库位置：%1\n").arg(libraryRoot);
    ImportService service(database, libraryRoot, options);
    const ImportSummary summary = service.importPaths(paths, [&out](int done, int total, const QString &path) {
        out << QStringLiteral("[%1/%2] %3\n").arg(done).arg(total).arg(path);
        out.flush();
    });

    for (const ImportResult &r : summary.results) {
        const QString line = QStringLiteral("%1  %2  %3")
                .arg(importStatusText(r.status), r.title.isEmpty() ? r.sourcePath : r.title, r.message);
        out << line << QLatin1Char('\n');
    }
    out << QStringLiteral("汇总：导入 %1 / 重复 %2 / 不支持 %3 / 失败 %4\n")
               .arg(summary.imported()).arg(summary.duplicates())
               .arg(summary.unsupported()).arg(summary.failed());
    out.flush();

    return summary.failed() > 0 ? 1 : 0;
}
