#pragma once

#include <QColor>
#include <QMenu>
#include <QString>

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

/**
 * 所有弹出菜单（工具栏 / 右键 / 设置页下拉）共用这一套纸白圆角样式。
 * QMenu 是独立顶层 Popup 窗口，不继承主窗口 QSS；要真正裁出圆角还必须：
 *  - FramelessWindowHint + NoDropShadowWindowHint
 *  - WA_TranslucentBackground（圆角外的区域变透明，而不是露出黑色方角）
 * 统一走 polishMenu()，避免每个页面各写一份慢慢跑偏。
 */
inline QString menuStyle()
{
    return QStringLiteral(R"QSS(
        QMenu {
            background-color: #fbfaf6;
            border: 1px solid #ded7c8;
            border-radius: 10px;
            padding: 6px;
            color: #2a2721;
            font-family: "Microsoft YaHei UI";
            font-size: 12px;
        }
        QMenu::item {
            padding: 8px 30px 8px 12px;
            margin: 1px 3px;
            border-radius: 6px;
            background: transparent;
        }
        QMenu::item:selected {
            background-color: #f0e4d5;
            color: #6f4724;
        }
        QMenu::item:disabled {
            color: #a39b8c;
            background: transparent;
        }
        QMenu::separator {
            height: 1px;
            background: #ebe6da;
            margin: 6px 9px;
        }
        QMenu::right-arrow {
            image: none;
            width: 0px;
            height: 0px;
        }
    )QSS");
}

inline void polishMenu(QMenu *menu)
{
    if (!menu)
        return;
    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    menu->setAttribute(Qt::WA_TranslucentBackground, true);
    menu->setStyleSheet(menuStyle());
}

} // namespace Theme
