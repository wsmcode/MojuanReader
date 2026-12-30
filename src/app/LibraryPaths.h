#pragma once

#include <QString>
#include <QStringList>

/**
 * 书库目录约定（数据位置统一从这里取，不散落在各处）。
 *
 * 目录结构：
 *   <root>/
 *     mojuan.db       SQLite 书库
 *     files/          导入后的原始文件 / 复制副本
 *     covers/         封面缓存
 *     logs/           运行日志
 *
 * 两套完全隔离的库：
 *   - 正式库：Main，默认开发期目录 F:\my\MojuanReader-data
 *   - 测试库：Test，默认目录 F:\my\MojuanReader-testdata\library
 *     测试源文件放在 F:\my\MojuanReader-testdata\samples，重置测试库不会动到样本
 *
 * 可通过环境变量覆盖（方便把数据放到别的盘）：
 *   MOJUAN_LIBRARY_ROOT       覆盖正式库根目录
 *   MOJUAN_TEST_LIBRARY_ROOT  覆盖测试库根目录
 *
 * 注意：AppData 只是以后首次启动位置选择弹窗里的一个候选默认值，
 * 在用户明确选择之前不会把书库写到 C 盘。
 */
class LibraryPaths
{
public:
    enum class Mode { Main, Test };

    static constexpr const char *kTestFlag = "--test-library";

    // 开发期默认根目录（首次启动弹窗做出来之前先用这里）
    static QString defaultMainRoot();
    static QString defaultTestRoot();

    // 实际生效的根目录（环境变量优先）
    static QString mainRoot();
    static QString testRoot();
    static QString root(Mode mode);

    // 根据命令行参数判断是否以测试库模式启动
    static Mode modeFromArgs(const QStringList &args);

    // 同一根目录下的各个子路径
    static QString databasePath(const QString &root);
    static QString filesDir(const QString &root);
    static QString coversDir(const QString &root);
    static QString logsDir(const QString &root);
};
