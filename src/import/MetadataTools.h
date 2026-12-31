#pragma once

#include <QString>

/**
 * 第 14 步 · 书架“智能处理”用到的纯数据工具（不依赖界面 / 数据库）：
 *  - 简繁转换：Windows 走系统自带的 LCMapStringEx（不引第三方词表），其它平台原样返回
 *  - 文件名解析：按常见命名规则从文件名里拆出标题 / 作者 / 出版年份，
 *    供“导入时自动补全元数据”和书架“整理 → 按文件名自动补全元数据”共用
 */
namespace MetadataTools {

QString toSimplified(const QString &text);    // 繁体 -> 简体
QString toTraditional(const QString &text);   // 简体 -> 繁体

struct FilenameInfo
{
    QString title;          // 清理后的标题（去掉作者、年份、状态 / 卷号等括号噪声）
    QString author;         // 解析出的作者，可能为空
    QString publishedOn;    // 解析出的出版年份（四位数字），可能为空
};

/** 解析不带扩展名的文件名（文件夹名 / 压缩包名 / TXT 文件名）。无法识别时 title 原样返回。 */
FilenameInfo parseFilenameStem(const QString &stem);

/**
 * 从书库里的文件记录路径取出“原始文件名”（不带扩展名，不修改磁盘文件）：
 *  - 文件夹：取文件夹名
 *  - 压缩包 / TXT 等文件：取去扩展名的文件名
 * 用于“补全有误时调出原始文件名手动改回 / 用原始文件名”。
 */
QString rawStemFromPath(const QString &path, bool treatAsFolder = false);

} // namespace MetadataTools
