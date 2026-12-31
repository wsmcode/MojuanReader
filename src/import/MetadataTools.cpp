#include "MetadataTools.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

#ifdef Q_OS_WIN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace MetadataTools {

namespace {

#ifdef Q_OS_WIN
QString mapChineseWithLocale(const QString &text, DWORD flags, const wchar_t *localeName)
{
    if (text.isEmpty())
        return text;
    const int srcLen = text.size();
    QString out;
    out.resize(srcLen);
    const int mapped = LCMapStringEx(localeName, flags,
                                     reinterpret_cast<LPCWSTR>(text.utf16()), srcLen,
                                     reinterpret_cast<LPWSTR>(out.data()), srcLen,
                                     nullptr, nullptr, 0);
    if (mapped <= 0)
        return QString();
    out.resize(mapped);
    return out;
}
#endif

QString normalizeSpaces(const QString &text)
{
    QString s = text;
    s.replace(QChar(0x3000), QLatin1Char(' '));
    s = s.simplified();
    return s;
}

QString trimSeparators(const QString &text)
{
    QString s = text.trimmed();
    static const QString seps = QStringLiteral(" \t-_—–|·:：、,，.。~～");
    while (!s.isEmpty() && seps.contains(s.front()))
        s.remove(0, 1);
    while (!s.isEmpty() && seps.contains(s.back()))
        s.chop(1);
    return s.trimmed();
}

bool isNoiseToken(const QString &token)
{
    const QString t = token.trimmed();
    if (t.isEmpty())
        return true;

    static const QStringList keywords = {
        QStringLiteral("完结"), QStringLiteral("連載"), QStringLiteral("连载"), QStringLiteral("全彩"),
        QStringLiteral("黑白"), QStringLiteral("短篇"), QStringLiteral("长篇"), QStringLiteral("長篇"),
        QStringLiteral("汉化"), QStringLiteral("漢化"), QStringLiteral("翻译"), QStringLiteral("翻譯"),
        QStringLiteral("生肉"), QStringLiteral("熟肉"), QStringLiteral("无修"), QStringLiteral("無修"),
        QStringLiteral("高清"), QStringLiteral("扫描"), QStringLiteral("掃描"), QStringLiteral("字幕"),
        QStringLiteral("制作"), QStringLiteral("製作"), QStringLiteral("发布"), QStringLiteral("發布"),
        QStringLiteral("搬运"), QStringLiteral("搬運"), QStringLiteral("整理"), QStringLiteral("单行本"),
        QStringLiteral("單行本"), QStringLiteral("杂志"), QStringLiteral("雜誌"), QStringLiteral("话"),
        QStringLiteral("話"), QStringLiteral("卷"), QStringLiteral("册"), QStringLiteral("冊"),
        QStringLiteral("集"), QStringLiteral("第"), QStringLiteral("页"), QStringLiteral("頁"),
        QStringLiteral("manga"), QStringLiteral("comic"), QStringLiteral("raw"), QStringLiteral("scan"),
        QStringLiteral("volume"), QStringLiteral("vol"),
    };
    const QString lower = t.toLower();
    for (const QString &kw : keywords) {
        if (lower.contains(kw))
            return true;
    }

    static const QRegularExpression reVersion(
        QStringLiteral("^(?:(?:v|vol|volume|ch|chapter|no|part|season|s)\\s*\\.?\\s*\\d+(?:\\s*[-~～]\\s*\\d+)?|"
                       "\\d+\\s*(?:[-~～]\\s*\\d+)?(?:卷|册|冊|话|話|集|页|頁)|"
                       "全?\\d+\\s*(?:话|話|集|卷)|"
                       "r\\s*-?\\s*18|18\\s*禁)$"),
        QRegularExpression::CaseInsensitiveOption);
    if (reVersion.match(t).hasMatch())
        return true;
    return false;
}

bool looksLikeAuthorName(const QString &token)
{
    const QString t = trimSeparators(token);
    if (t.isEmpty() || t.size() > 16)
        return false;
    if (isNoiseToken(t))
        return false;
    // 作者名里不会出现数字或句读标点
    for (const QChar ch : t) {
        if (ch.isDigit())
            return false;
    }
    static const QString punct = QStringLiteral("，。！？、：:；;!?,.\"'“”‘’()（）[]【】");
    for (const QChar &p : punct) {
        if (t.contains(p))
            return false;
    }
    // 纯英文的长短语（如 "Starting Life"）更可能是副标题而不是作者
    bool hasCjk = false;
    for (const QChar ch : t) {
        if (ch.unicode() >= 0x2E80) {
            hasCjk = true;
            break;
        }
    }
    if (!hasCjk && t.contains(QLatin1Char(' ')))
        return false;
    return true;
}

QChar closingBracket(QChar open)
{
    if (open == QLatin1Char('['))
        return QLatin1Char(']');
    if (open == QChar(0x3010))   // 【
        return QChar(0x3011);    // 】
    if (open == QLatin1Char('('))
        return QLatin1Char(')');
    if (open == QChar(0xFF08))   // （
        return QChar(0xFF09);    // ）
    if (open == QChar(0x300C))   // 「
        return QChar(0x300D);    // 」
    return QChar();
}

bool isOpeningBracket(QChar ch)
{
    return !closingBracket(ch).isNull();
}

struct Segment
{
    bool bracket = false;
    QString text;
    QChar opener;
};

QList<Segment> splitSegments(const QString &s)
{
    QList<Segment> segs;
    QString plain;
    auto flushPlain = [&] {
        if (!plain.isEmpty()) {
            segs.append({ false, plain, QChar() });
            plain.clear();
        }
    };
    int i = 0;
    while (i < s.size()) {
        const QChar ch = s.at(i);
        const QChar close = closingBracket(ch);
        if (close.isNull()) {
            plain.append(ch);
            ++i;
            continue;
        }
        int end = i + 1;
        while (end < s.size() && s.at(end) != close)
            ++end;
        if (end >= s.size()) {   // 没有闭合：当普通字符处理
            plain.append(ch);
            ++i;
            continue;
        }
        flushPlain();
        segs.append({ true, s.mid(i + 1, end - i - 1).trimmed(), ch });
        i = end + 1;
    }
    flushPlain();
    return segs;
}

QString formatBracketSegment(QChar opener, const QString &text)
{
    if (opener == QChar(0xFF08))
        return QStringLiteral("（%1）").arg(text);
    if (opener == QChar(0x3010))
        return QStringLiteral("【%1】").arg(text);
    if (opener == QChar(0x300C))
        return QStringLiteral("「%1」").arg(text);
    return QStringLiteral("(%1)").arg(text);
}

} // namespace

QString toSimplified(const QString &text)
{
#ifdef Q_OS_WIN
    // 0x02000000 = LCMAP_SIMPLIFIED_CHINESE
    const QString mapped = mapChineseWithLocale(text, 0x02000000, L"zh-CN");
    if (!mapped.isEmpty())
        return mapped;
    const QString fallback = mapChineseWithLocale(text, 0x02000000, L"zh-TW");
    return fallback.isEmpty() ? text : fallback;
#else
    return text;
#endif
}

QString toTraditional(const QString &text)
{
#ifdef Q_OS_WIN
    // 0x04000000 = LCMAP_TRADITIONAL_CHINESE
    const QString mapped = mapChineseWithLocale(text, 0x04000000, L"zh-TW");
    if (!mapped.isEmpty())
        return mapped;
    const QString fallback = mapChineseWithLocale(text, 0x04000000, L"zh-CN");
    return fallback.isEmpty() ? text : fallback;
#else
    return text;
#endif
}

QString rawStemFromPath(const QString &path, bool treatAsFolder)
{
    const QString clean = path.trimmed();
    if (clean.isEmpty())
        return QString();
    const QFileInfo info(clean);
    const QString name = (treatAsFolder || info.isDir()) ? info.fileName() : info.completeBaseName();
    return normalizeSpaces(name);
}

FilenameInfo parseFilenameStem(const QString &stem)
{
    FilenameInfo info;
    const QString normalized = normalizeSpaces(stem);
    info.title = normalized;
    if (normalized.isEmpty())
        return info;

    QList<Segment> segs = splitSegments(normalized);
    QString author;
    QString year;

    static const QRegularExpression reYear(QStringLiteral("^((?:19|20)\\d{2})\\s*年?$"));
    static const QRegularExpression reAuthorPrefix(
        QStringLiteral("^(?:作者|原作|作画|作畫|画师|畫師|绘者|繪者|作|著|画|畫)\\s*[:：]?\\s*(.+)$"));

    // 第一遍：显式“作者：X”、年份、噪声括号（汉化组 / 完结 / 卷号等）直接消费掉
    QList<int> authorCandidates;
    for (int i = 0; i < segs.size(); ++i) {
        Segment &seg = segs[i];
        if (!seg.bracket)
            continue;
        const QString t = seg.text.trimmed();
        const QRegularExpressionMatch yearMatch = reYear.match(t);
        if (yearMatch.hasMatch()) {
            if (year.isEmpty())
                year = yearMatch.captured(1);
            seg.text.clear();
            continue;
        }
        const QRegularExpressionMatch authorMatch = reAuthorPrefix.match(t);
        if (authorMatch.hasMatch()) {
            if (author.isEmpty())
                author = trimSeparators(authorMatch.captured(1));
            seg.text.clear();
            continue;
        }
        if (isNoiseToken(t)) {
            seg.text.clear();
            continue;
        }
        if (looksLikeAuthorName(t))
            authorCandidates.append(i);
    }

    // 第二遍：还没拿到作者时，从“开头 / 结尾”的候选括号里取一个作者
    //  - [作者] 标题 / 【作者】标题  -> 开头
    //  - 标题 (作者)               -> 结尾
    //  - [汉化组][作者] 标题        -> 开头里取最后一个
    if (author.isEmpty() && !authorCandidates.isEmpty()) {
        int firstPlain = -1;
        int lastPlain = -1;
        for (int i = 0; i < segs.size(); ++i) {
            const bool plainText = !segs.at(i).bracket && !segs.at(i).text.trimmed().isEmpty();
            if (plainText) {
                if (firstPlain < 0)
                    firstPlain = i;
                lastPlain = i;
            }
        }
        int chosen = -1;
        for (int idx : authorCandidates) {
            if (firstPlain < 0 || idx < firstPlain)
                chosen = idx;   // 开头括号，取最靠后的一个
        }
        if (chosen < 0 && lastPlain >= 0) {
            for (int idx : authorCandidates) {
                if (idx > lastPlain)
                    chosen = idx;
            }
        }
        if (chosen < 0 && firstPlain >= 0 && lastPlain >= 0)
            chosen = authorCandidates.first();
        if (chosen >= 0) {
            author = trimSeparators(segs.at(chosen).text);
            segs[chosen].text.clear();
        }
    }

    // 组装标题：保留没用掉的括号（例如副标题），去掉被消费掉的括号
    QString title;
    for (const Segment &seg : segs) {
        if (seg.bracket) {
            if (!seg.text.trimmed().isEmpty())
                title += formatBracketSegment(seg.opener, seg.text.trimmed());
        } else {
            title += seg.text;
        }
    }
    title = trimSeparators(normalizeSpaces(title));

    // 第三遍：标题里的 “标题 - 作者” / “标题 by 作者”
    if (author.isEmpty()) {
        static const QRegularExpression reDash(
            QStringLiteral("^(.*\\S)\\s+(?:-|–|—)\\s+(\\S.{0,15})$"));
        const QRegularExpressionMatch m = reDash.match(title);
        if (m.hasMatch() && looksLikeAuthorName(m.captured(2))) {
            title = trimSeparators(m.captured(1));
            author = trimSeparators(m.captured(2));
        }
    }
    if (author.isEmpty()) {
        static const QRegularExpression reBy(QStringLiteral("^(.*\\S)\\s+by\\s+(\\S.{0,15})$"),
                                             QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = reBy.match(title);
        if (m.hasMatch() && looksLikeAuthorName(m.captured(2))) {
            title = trimSeparators(m.captured(1));
            author = trimSeparators(m.captured(2));
        }
    }

    // 第四遍：去掉标题末尾的卷 / 话编号（v01、Vol.2、第3卷、4话……）
    static const QRegularExpression reVolumeSuffix(
        QStringLiteral("\\s*(?:(?:v|vol\\.?|volume|ch\\.?|chapter)\\s*\\d{1,3}|"
                       "第\\s*\\d{1,3}\\s*[卷册冊话話集]|\\d{1,3}\\s*[卷册冊话話集])\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    title.remove(reVolumeSuffix);
    title = trimSeparators(title);

    if (title.isEmpty())
        title = normalized;

    info.title = title;
    info.author = author;
    info.publishedOn = year;
    return info;
}

} // namespace MetadataTools
