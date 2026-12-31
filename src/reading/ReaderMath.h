#pragma once

#include <QPair>
#include <QtGlobal>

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
