#pragma once

#include <QString>

/**
 * 书库目录约定（数据位置统一从这里取，不散落在各处）。
 *
 * 原则：个人数据与软件目录分离。
 *   - 软件/源码在仓库目录（例如 F:\my\MojuanReader），升级或重置仓库不影响书库；
 *   - 书库（数据库、导入文件、封面、日志）在独立的数据目录，不放进仓库、不放 C 盘默认位置。
 *
 * 目录结构：
 *   <root>/
 *     mojuan.db       SQLite 书库
 *     files/          导入后的原始文件 / 复制副本
 *     covers/         封面缓存
 *     logs/           运行日志
 *
 * 书库只有一种，不存在单独的“测试库模式”：测试时同样走这套目录和同一套业务代码，
 * 只是导入的样本不同；需要清空时用设置里的重置按钮即可。
 *
 * 根目录选择顺序：
 *   1. 用户在首次启动的位置选择弹窗里选定的路径（AppSettings::libraryRoot()）；
 *   2. 弹窗做出来之前，或用户尚未选择时，开发期默认的 F:\my\MojuanReader-data。
 *
 * 注意：AppData 只是以后弹窗里的一个候选默认值，在用户明确选择之前不会把书库写到 C 盘。
 */
class LibraryPaths
{
public:
    // 开发期默认根目录（首次启动位置选择弹窗做出来之前先用这里）
    static QString defaultRoot();

    // 同一根目录下的各个子路径
    static QString databasePath(const QString &root);
    static QString filesDir(const QString &root);
    static QString coversDir(const QString &root);
    static QString logsDir(const QString &root);
};
