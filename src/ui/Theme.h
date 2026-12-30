#pragma once

#include <QColor>

/**
 * 全局配色（纸白 + 墨色 + 赭石棕）：
 * 所有界面颜色都从这里取，不再在各个控件里各写一份十六进制。
 *  - 纸白 kPaper：窗口卡片底色
 *  - 卡片 kCard：比纸白略亮一点的卡片 / 面板
 *  - 墨色 kInk / kInkSoft / kMuted：主文字 / 次级文字 / 弱提示
 *  - 赭石棕 kAccent：唯一的强调色（选中态、进度、主按钮、小说标记）
 */
namespace Theme {

inline const QColor kPaper(0xf1, 0xef, 0xe8);        // 纸白底色
inline const QColor kCard(0xfb, 0xfa, 0xf6);         // 卡片
inline const QColor kInk(0x1c, 0x1a, 0x15);          // 主文字
inline const QColor kInkSoft(0x4a, 0x45, 0x3b);      // 次级文字
inline const QColor kMuted(0x8c, 0x85, 0x78);        // 弱提示
inline const QColor kHairline(0xe1, 0xdc, 0xd0);     // 细线
inline const QColor kHairlineSoft(0xe9, 0xe5, 0xda); // 更淡的细线
inline const QColor kWash(0xec, 0xe8, 0xdd);         // 浅一档的纸色（占位条、进度槽）

inline const QColor kAccent(0x9a, 0x5f, 0x2f);       // 赭石棕
inline const QColor kAccentDeep(0x86, 0x51, 0x27);   // 赭石棕加深（hover / 强调文字）
inline const QColor kAccentSoft(0xf0, 0xe4, 0xd5);   // 淡赭石（选中底、标签底）

inline const QColor kGlassTint(0xf1, 0xef, 0xe8, 165); // 毛玻璃蒙层：纸白 + 约 65% 不透明度

} // namespace Theme
