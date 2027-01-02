#pragma once

#include <QPair>
#include <QVector>
#include <QtGlobal>
#include <cmath>

/**
 * 阅读窗口用到的纯计算（不依赖界面控件，方便自动化测试）：
 *  - 漫画双页模式的“跨页”分组：封面（第 1 页）单独一页，之后每两页一组：
 *      [0] [1,2] [3,4] ...
 *    这是多数单行本的分页习惯（封面不跟内页拼在一起）。
 *  - 下一页 / 上一页跨页的起始页号
 *  - 进度百分比：漫画按页、小说按“章 + 章内位置”
 */
namespace ReaderMath {

/** 与 pageIndex 同处一个跨页的第一页 / 第二页（第二页为 -1 表示只有一页，或已经到最后一页） */
inline QPair<int, int> spreadForPage(int pageIndex, int pageCount, bool coverAlone = true)
{
    if (pageCount <= 0)
        return {0, -1};
    const int p = qBound(0, pageIndex, pageCount - 1);

    int first = 0;
    if (!coverAlone)
        first = (p / 2) * 2;
    else if (p == 0)
        first = 0;
    else
        first = (p % 2 == 1) ? p : p - 1;

    int second = first + 1;
    if (coverAlone && first == 0)
        second = -1;             // 封面单独一页
    if (second >= pageCount)
        second = -1;
    return {first, second};
}

/** 下一跨页的起始页；已经在最后一跨页时返回当前起始页 */
inline int nextSpreadStart(int currentStart, int pageCount, bool coverAlone = true)
{
    if (pageCount <= 1)
        return 0;
    const int cur = spreadForPage(currentStart, pageCount, coverAlone).first;
    int candidate = cur + 2;
    if (coverAlone && cur == 0)
        candidate = 1;           // [0] 之后是 [1,2]
    if (candidate >= pageCount)
        return cur;
    return spreadForPage(candidate, pageCount, coverAlone).first;
}

/** 上一跨页的起始页；已经在第一跨页时返回 0 */
inline int prevSpreadStart(int currentStart, int pageCount, bool coverAlone = true)
{
    if (pageCount <= 1)
        return 0;
    const int cur = spreadForPage(currentStart, pageCount, coverAlone).first;
    if (cur <= 0)
        return 0;
    return spreadForPage(qMax(0, cur - 2), pageCount, coverAlone).first;
}

/** 漫画整本进度（0~100）：读到第 pageIndex 页（从 0 数）时，已读完 (pageIndex+1)/pageCount */
inline double comicPercent(int pageIndex, int pageCount)
{
    if (pageCount <= 0)
        return 0.0;
    return qBound(0.0, double(pageIndex + 1) * 100.0 / double(pageCount), 100.0);
}

/**
 * 进度条把一个漫画分集拆成多少“阅读单元”：
 *  - 单页 / 卷轴：一页一个单元；
 *  - 双页：一个跨页一个单元（封面单独一页，之后两页一组），进度条按跨页分段。
 * 返回每单元覆盖的集内页号区间 [first, last]（均含端点）。
 */
inline QVector<QPair<int, int>> progressUnits(int pageCount, bool doubleMode)
{
    QVector<QPair<int, int>> units;
    if (pageCount <= 0)
        return units;
    if (!doubleMode) {
        units.reserve(pageCount);
        for (int p = 0; p < pageCount; ++p)
            units.append({p, p});
        return units;
    }
    units.reserve((pageCount + 1) / 2 + 1);
    int start = 0;
    for (int guard = 0; guard <= pageCount; ++guard) {
        const QPair<int, int> sp = spreadForPage(start, pageCount, true);
        const int last = sp.second >= 0 ? sp.second : sp.first;
        units.append({sp.first, last});
        const int next = nextSpreadStart(sp.first, pageCount, true);
        if (next <= sp.first || last >= pageCount - 1)
            break;
        start = next;
    }
    return units;
}

/**
 * 超长分集的进度条自适应分组：把相邻阅读单元合并为一段，避免几百页时每段细成一条发丝。
 *  - 一集超过 100 个阅读单元后至少 2 个单元并一段（页数再多也不会重新回到一页一段的细丝）；
 *  - 同时结合进度条实际像素宽度：每段至少保留约 7px（含段间缝），窄窗口会自动再合并一些；
 *  - 不超过 100 个阅读单元时通常一段一单元；只有窗口非常窄、一段不足 7px 时才顺带合并。
 */
inline int progressBlockSize(int unitCount, double barWidth, bool doubleMode = false)
{
    if (unitCount <= 0)
        return 1;
    Q_UNUSED(doubleMode);
    const int countFloor = unitCount > 100 ? 2 : 1;
    const double usable = qMax(1.0, barWidth);
    const int maxSegs = qMax(1, int(std::floor(usable / 7.0)));
    int block = qMax(1, int(std::ceil(double(unitCount) / double(maxSegs))));
    block = qMax(block, countFloor);
    return qBound(1, block, unitCount);
}

/** 小说整本进度（0~100）：chapterIndex 从 0 数，fraction 是章内滚动位置 0~1 */
inline double novelPercent(int chapterIndex, int chapterCount, double fraction)
{
    if (chapterCount <= 0)
        return 0.0;
    const double f = qBound(0.0, fraction, 1.0);
    const double cur = qBound(0, chapterIndex, chapterCount - 1) + f;
    return qBound(0.0, cur * 100.0 / double(chapterCount), 100.0);
}

} // namespace ReaderMath
