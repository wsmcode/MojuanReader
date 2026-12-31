#pragma once

#include "data/Models.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

/**
 * 小说文本（第 11 步阅读窗口用）：
 *  - 从 BookFile（目前支持 TXT）读入全文，自动识别编码：
 *      UTF-8（含 BOM）/ UTF-16（BOM）/ 其余按系统编码（中文 Windows 为 GBK）兜底
 *  - 按行识别章节标题并切分成章（“第 1 章 / 第一章 / 序章 / 楔子 / 尾声 / Chapter 1 …”）；
 *    没有识别到任何章节标题时整本作为一章“全文”
 *  - 同一套切分规则也被导入链路（ImportService 导入 TXT）用来写入 chapters 表，
 *    保证数据库里的章节和阅读窗口里的章节一一对应
 *  - 纯数据类，不依赖 Qt Widgets；章节正文整本常驻内存（普通小说几 MB，足够）
 */
class NovelDocument
{
public:
    bool open(const BookFile &file, QString *error = nullptr);
    bool isOpen() const { return m_open; }

    int chapterCount() const { return m_titles.size(); }
    QString chapterTitle(int index) const { return m_titles.value(index); }
    QString chapterText(int index) const { return m_bodies.value(index); }
    /** 非空白字符数（导入时写入 chapters.word_count） */
    int chapterCharCount(int index) const;

    /** 读文件并解码成文本；空文件 / 读不到返回空串并写 error */
    static QString readTextFile(const QString &path, QString *error = nullptr);
    /** 字节流解码：BOM 优先，其次严格 UTF-8，再退回系统编码（GBK） */
    static QString decodeText(const QByteArray &bytes);
    /** 按章节标题切分；没有标题时返回 1 章“全文” */
    static void splitChapters(const QString &text, QStringList *titles, QStringList *bodies);

private:
    bool m_open = false;
    QStringList m_titles;
    QStringList m_bodies;
};
