#include "NovelDocument.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringConverter>
#include <QVector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

#ifdef Q_OS_WIN
/** 按 Windows 代码页解码（GB18030 = 54936，GBK = 936），不依赖当前系统区域设置 */
QString decodeCodePage(const QByteArray &bytes, UINT codePage)
{
    if (bytes.isEmpty() || bytes.size() > INT_MAX)
        return QString();
    const int size = static_cast<int>(bytes.size());
    const int need = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, bytes.constData(), size,
                                         nullptr, 0);
    if (need <= 0)
        return QString();
    QString out;
    out.resize(need);
    const int got = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, bytes.constData(), size,
                                        reinterpret_cast<wchar_t *>(out.data()), need);
    if (got <= 0)
        return QString();
    out.resize(got);
    return out;
}
#endif

void setErr(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

/** 章节标题行判定：短、无句读，且以“第 N 章 / 回 / 节 / 卷 / 集 / 部 / 篇 / 话”或常见特殊章节名开头 */
bool isChapterHeading(const QString &trimmedLine)
{
    if (trimmedLine.isEmpty() || trimmedLine.size() > 34)
        return false;

    // 标题里不该出现句号 / 逗号 / 分号这类正文标点（避免把“第一章的内容。…”这种正文误判成标题）
    static const QRegularExpression kSentencePunct(QStringLiteral("[。；，]"));
    if (kSentencePunct.match(trimmedLine).hasMatch())
        return false;

    static const QRegularExpression kChinese(QStringLiteral(
        u"^第\\s*[0-9０-９零〇一二三四五六七八九十百千万两]+\\s*[章节回卷集部篇话]"
        u"(?:\\s*[:：、.．\\-—]?\\s*\\S.{0,26})?$"));
    if (kChinese.match(trimmedLine).hasMatch())
        return true;

    static const QRegularExpression kEnglish(QStringLiteral(
        u"^(?:Chapter|CHAPTER|Ch\\.?)\\s*[0-9]+(?:\\s*[:：.\\-—]?\\s*\\S.{0,26})?$"));
    if (kEnglish.match(trimmedLine).hasMatch())
        return true;

    static const QRegularExpression kSpecial(QStringLiteral(
        u"^(?:序章|序言|楔子|引子|前言|后记|尾声|终章|番外.{0,20}|Prologue|Epilogue|Introduction)$"),
        QRegularExpression::CaseInsensitiveOption);
    return kSpecial.match(trimmedLine).hasMatch();
}

} // namespace

QString NovelDocument::decodeText(const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return QString();

    // 1) BOM 优先
    if (bytes.startsWith("\xEF\xBB\xBF")) {
        QStringDecoder d(QStringConverter::Utf8);
        QString s = d(bytes.mid(3));
        return s;
    }
    if (bytes.size() >= 2 && static_cast<uchar>(bytes.at(0)) == 0xFF
        && static_cast<uchar>(bytes.at(1)) == 0xFE) {
        QStringDecoder d(QStringConverter::Utf16LE);
        return d(bytes.mid(2));
    }
    if (bytes.size() >= 2 && static_cast<uchar>(bytes.at(0)) == 0xFE
        && static_cast<uchar>(bytes.at(1)) == 0xFF) {
        QStringDecoder d(QStringConverter::Utf16BE);
        return d(bytes.mid(2));
    }

    // 2) 严格 UTF-8：遇到非法字节序列 hasError() 为 true
    QStringDecoder utf8(QStringConverter::Utf8);
    QString s = utf8(bytes);
    if (!utf8.hasError()) {
        if (s.startsWith(QChar(0xFEFF)))
            s.remove(0, 1);
        return s;
    }

    // 3) 兜底：中文旧文本 GB18030 / GBK。Windows 上显式指定代码页，英文系统区域设置也能正确解码，
    //    不再依赖 QStringConverter::System（它的结果取决于当前 Windows 区域，CI 英文 runner 上会变成乱码）
#ifdef Q_OS_WIN
    if (const QString gb18030 = decodeCodePage(bytes, 54936); !gb18030.isEmpty())
        return gb18030;
    if (const QString gbk = decodeCodePage(bytes, 936); !gbk.isEmpty())
        return gbk;
#endif
    QStringDecoder sys(QStringConverter::System);
    s = sys(bytes);
    if (sys.hasError())
        return QString::fromLocal8Bit(bytes);
    return s;
}

QString NovelDocument::readTextFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setErr(error, QStringLiteral("无法打开文本文件：%1").arg(file.errorString()));
        return QString();
    }
    if (file.size() > 64LL * 1024 * 1024) {
        setErr(error, QStringLiteral("文本文件过大（超过 64MB）"));
        return QString();
    }
    const QByteArray bytes = file.readAll();
    if (bytes.trimmed().isEmpty()) {
        setErr(error, QStringLiteral("文本文件是空的"));
        return QString();
    }
    return decodeText(bytes);
}

void NovelDocument::splitChapters(const QString &text, QStringList *titles, QStringList *bodies)
{
    if (!titles || !bodies)
        return;
    titles->clear();
    bodies->clear();

    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QStringList lines = normalized.split(QLatin1Char('\n'));
    struct Mark
    {
        int line = 0;
        QString title;
    };
    QVector<Mark> marks;
    for (int i = 0; i < lines.size(); ++i) {
        const QString t = lines.at(i).trimmed();
        if (isChapterHeading(t))
            marks.append({i, t.left(40)});
    }

    auto joinLines = [&lines](int fromLine, int toLine) {
        QStringList seg;
        seg.reserve(qMax(0, toLine - fromLine));
        for (int i = fromLine; i < toLine && i < lines.size(); ++i)
            seg.append(lines.at(i));
        while (!seg.isEmpty() && seg.first().trimmed().isEmpty())
            seg.removeFirst();
        while (!seg.isEmpty() && seg.last().trimmed().isEmpty())
            seg.removeLast();
        return seg.join(QLatin1Char('\n'));
    };

    if (marks.isEmpty()) {
        titles->append(QStringLiteral("全文"));
        bodies->append(normalized.trimmed());
        return;
    }

    QStringList outTitles;
    QStringList outBodies;

    // 第一章标题之前的正文单独成“前言”
    if (marks.first().line > 0) {
        const QString preface = joinLines(0, marks.first().line);
        if (!preface.isEmpty()) {
            outTitles.append(QStringLiteral("前言"));
            outBodies.append(preface);
        }
    }
    for (int k = 0; k < marks.size(); ++k) {
        const int from = marks.at(k).line + 1;
        const int to = (k + 1 < marks.size()) ? marks.at(k + 1).line : lines.size();
        const QString body = joinLines(from, to);
        if (body.isEmpty())
            continue;   // 目录式的空标题行（没有正文）直接丢掉，避免出现一堆空章节
        outTitles.append(marks.at(k).title);
        outBodies.append(body);
    }

    if (outTitles.isEmpty()) {
        // 所有识别出来的标题下面都没有正文：退化为整本一章
        titles->append(QStringLiteral("全文"));
        bodies->append(normalized.trimmed());
        return;
    }
    *titles = outTitles;
    *bodies = outBodies;
}

int NovelDocument::chapterCharCount(int index) const
{
    if (index < 0 || index >= m_bodies.size())
        return 0;
    const QString &body = m_bodies.at(index);
    int n = 0;
    for (const QChar ch : body) {
        if (!ch.isSpace())
            ++n;
    }
    return n;
}

bool NovelDocument::open(const BookFile &file, QString *error)
{
    m_open = false;
    m_titles.clear();
    m_bodies.clear();

    if (file.kind != FileKind::Txt) {
        setErr(error, QStringLiteral("目前只支持直接阅读 TXT 小说（EPUB 等格式等后续接入）"));
        return false;
    }
    if (!QFileInfo::exists(file.path)) {
        setErr(error, QStringLiteral("小说文件不存在：%1").arg(file.path));
        return false;
    }
    QString readErr;
    const QString text = readTextFile(file.path, &readErr);
    if (text.isEmpty()) {
        setErr(error, readErr.isEmpty() ? QStringLiteral("文本文件是空的") : readErr);
        return false;
    }
    splitChapters(text, &m_titles, &m_bodies);
    if (m_titles.isEmpty()) {
        setErr(error, QStringLiteral("没有读到任何章节"));
        return false;
    }
    m_open = true;
    return true;
}
