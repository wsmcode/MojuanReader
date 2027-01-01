#pragma once

#include <QColor>
#include <QMenu>
#include <QRegularExpression>
#include <QString>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <cmath>

/**
 * 全局配色与外观处理（纸白 + 墨色 + 赭石棕为默认）：
 *  - 第 19 步起支持三套主题（paper 纸白 / sepia 暖纸 / night 夜墨）、自定义强调色与界面字号；
 *  - 界面里大量 QSS 仍然以纸白主题的原始色值书写，所有进入控件的 QSS 统一走 processQss()：
 *      按属性角色（文字 / 背景 / 边框）重映射颜色，并按 uiFontSize/14 缩放 font-size；
 *  - 自绘控件（标题栏、导航、卡片、封面占位、阅读窗口等）通过 paper()/ink() 等动态取色。
 */
namespace Theme {

struct Palette {
    QColor paper;
    QColor card;
    QColor ink;
    QColor inkSoft;
    QColor muted;
    QColor hairline;
    QColor hairlineSoft;
    QColor wash;
    QColor accent;
    QColor accentDeep;
    QColor accentSoft;
    QColor glassTint;
};

inline QString g_mode = QStringLiteral("paper");
inline QColor g_accent = QColor(0x9a, 0x5f, 0x2f);
inline int g_fontSize = 14;
inline bool g_privacy = false;
inline bool g_highContrast = false;

inline QColor mix(const QColor &a, const QColor &b, double t)
{
    t = std::max(0.0, std::min(1.0, t));
    return QColor(qRound(a.red() + (b.red() - a.red()) * t),
                  qRound(a.green() + (b.green() - a.green()) * t),
                  qRound(a.blue() + (b.blue() - a.blue()) * t),
                  qRound(a.alpha() + (b.alpha() - a.alpha()) * t));
}

inline QColor withAlpha(QColor c, int alpha)
{
    c.setAlpha(std::max(0, std::min(255, alpha)));
    return c;
}

inline bool isDarkMode()
{
    return g_mode == QLatin1String("night") || g_mode == QLatin1String("dark");
}

inline bool isSepiaMode()
{
    return g_mode == QLatin1String("sepia") || g_mode == QLatin1String("warm");
}

inline QString normalizedMode()
{
    if (isDarkMode())
        return QStringLiteral("night");
    if (isSepiaMode())
        return QStringLiteral("sepia");
    return QStringLiteral("paper");
}

inline Palette palette()
{
    Palette p;
    const QColor accentIn = g_accent.isValid() ? g_accent : QColor(0x9a, 0x5f, 0x2f);
    if (isDarkMode()) {
        p.paper = QColor(0x18, 0x16, 0x13);
        p.card = QColor(0x23, 0x20, 0x1c);
        p.ink = QColor(0xee, 0xe8, 0xdc);
        p.inkSoft = QColor(0xcd, 0xc4, 0xb5);
        p.muted = QColor(0x99, 0x90, 0x81);
        p.hairline = QColor(0x3a, 0x35, 0x2e);
        p.hairlineSoft = QColor(0x2e, 0x2a, 0x25);
        p.wash = QColor(0x2a, 0x26, 0x21);
        p.accent = mix(accentIn, QColor(255, 248, 238), 0.24);
        p.accentDeep = mix(p.accent, QColor(255, 250, 242), 0.14);
        p.accentSoft = mix(p.card, p.accent, 0.22);
        p.glassTint = withAlpha(p.paper, 165);
    } else if (isSepiaMode()) {
        p.paper = QColor(0xf0, 0xe8, 0xd8);
        p.card = QColor(0xfb, 0xf4, 0xe6);
        p.ink = QColor(0x29, 0x21, 0x18);
        p.inkSoft = QColor(0x52, 0x44, 0x34);
        p.muted = QColor(0x8d, 0x7e, 0x69);
        p.hairline = QColor(0xdd, 0xcf, 0xb8);
        p.hairlineSoft = QColor(0xe8, 0xdc, 0xc8);
        p.wash = QColor(0xe7, 0xdb, 0xc5);
        p.accent = accentIn;
        p.accentDeep = mix(accentIn, QColor(20, 14, 8), 0.12);
        p.accentSoft = mix(p.card, accentIn, 0.14);
        p.glassTint = withAlpha(p.paper, 165);
    } else {
        // paper（默认纸白）：保持原有色值不变
        p.paper = QColor(0xf1, 0xef, 0xe8);
        p.card = QColor(0xfb, 0xfa, 0xf6);
        p.ink = QColor(0x1c, 0x1a, 0x15);
        p.inkSoft = QColor(0x4a, 0x45, 0x3b);
        p.muted = QColor(0x8c, 0x85, 0x78);
        p.hairline = QColor(0xe1, 0xdc, 0xd0);
        p.hairlineSoft = QColor(0xe9, 0xe5, 0xda);
        p.wash = QColor(0xec, 0xe8, 0xdd);
        const QColor defaultAccent(0x9a, 0x5f, 0x2f);
        if (accentIn.name() == defaultAccent.name()) {
            p.accent = defaultAccent;
            p.accentDeep = QColor(0x86, 0x51, 0x27);
            p.accentSoft = QColor(0xf0, 0xe4, 0xd5);
        } else {
            p.accent = accentIn;
            p.accentDeep = mix(accentIn, QColor(18, 12, 8), 0.14);
            p.accentSoft = mix(p.card, accentIn, 0.14);
        }
        p.glassTint = withAlpha(p.paper, 165);
    }

    // 高对比度（无障碍）：白底纯黑字 / 黑底纯白字，边框与次要文字一起加深，强调色保持足够对比度
    if (g_highContrast) {
        if (isDarkMode()) {
            p.paper = QColor(0, 0, 0);
            p.card = QColor(0x0b, 0x0b, 0x0b);
            p.ink = QColor(255, 255, 255);
            p.inkSoft = QColor(0xf3, 0xf3, 0xf3);
            p.muted = QColor(0xcf, 0xcf, 0xcf);
            p.hairline = QColor(0xa8, 0xa8, 0xa8);
            p.hairlineSoft = QColor(0x6e, 0x6e, 0x6e);
            p.wash = QColor(0x22, 0x22, 0x22);
            p.accent = mix(accentIn, QColor(255, 214, 160), 0.22);
            p.accentDeep = mix(p.accent, QColor(255, 255, 255), 0.22);
            p.accentSoft = QColor(0x2f, 0x28, 0x1d);
            p.glassTint = withAlpha(p.paper, 240);
        } else {
            const bool sep = isSepiaMode();
            p.paper = sep ? QColor(0xff, 0xfd, 0xf6) : QColor(255, 255, 255);
            p.card = QColor(255, 255, 255);
            p.ink = QColor(0, 0, 0);
            p.inkSoft = QColor(0x14, 0x14, 0x14);
            p.muted = QColor(0x30, 0x30, 0x30);
            p.hairline = QColor(0x5a, 0x5a, 0x5a);
            p.hairlineSoft = QColor(0x84, 0x84, 0x84);
            p.wash = QColor(0xe4, 0xe4, 0xe4);
            QColor a = p.accent;
            int h = 0, s = 0, v = 0;
            a.getHsv(&h, &s, &v);
            a.setHsv(h, qBound(160, s, 255), qBound(35, v, 122));
            p.accent = a;
            p.accentDeep = mix(p.accent, QColor(0, 0, 0), 0.25);
            p.accentSoft = mix(p.card, p.accent, 0.16);
            p.glassTint = withAlpha(p.paper, 242);
        }
    }
    return p;
}

inline QColor paper()       { return palette().paper; }
inline QColor card()        { return palette().card; }
inline QColor ink()         { return palette().ink; }
inline QColor inkSoft()     { return palette().inkSoft; }
inline QColor muted()       { return palette().muted; }
inline QColor hairline()    { return palette().hairline; }
inline QColor hairlineSoft(){ return palette().hairlineSoft; }
inline QColor wash()        { return palette().wash; }
inline QColor accent()      { return palette().accent; }
inline QColor accentDeep()  { return palette().accentDeep; }
inline QColor accentSoft()  { return palette().accentSoft; }
inline QColor glassTint()   { return palette().glassTint; }

inline void configure(const QString &mode, const QColor &accentColor, int uiFontSize,
                      bool privacy = false, bool highContrast = false)
{
    g_mode = mode.trimmed().isEmpty() ? QStringLiteral("paper") : mode.trimmed();
    g_accent = accentColor.isValid() ? accentColor : QColor(0x9a, 0x5f, 0x2f);
    g_fontSize = std::max(10, std::min(28, uiFontSize));
    g_privacy = privacy;
    g_highContrast = highContrast;
}

inline void setPrivacy(bool on) { g_privacy = on; }
inline bool privacyEnabled() { return g_privacy; }
inline bool highContrastEnabled() { return g_highContrast; }

enum class ColorRole { Text, Background, Border };

inline bool isAccentFamily(const QColor &c)
{
    float h = 0, s = 0, v = 0;
    c.getHsvF(&h, &s, &v);
    const double hDeg = h * 360.0;
    const double chroma = s * v;
    return hDeg >= 12.0 && hDeg <= 50.0 && s > 0.10 && chroma > 0.065 && v > 0.14;
}

inline QColor mapAccentColor(const QColor &orig, const Palette &p)
{
    QColor a = p.accent;
    float oh = 0, os = 0, ov = 0;
    orig.getHsvF(&oh, &os, &ov);
    float ah = 0, as = 0, av = 0;
    a.getHsvF(&ah, &as, &av);
    const double od = ov, osd = os, add = av, asd = as, ahd = ah;
    QColor out;
    if (ov > 0.84 && os < 0.38) {
        // 很淡的强调色底 / 边：保持柔和底调，不变成重色块
        if (isDarkMode()) {
            out = mix(p.card, a, std::max(0.14, std::min(0.34, 0.16 + osd * 0.55)));
        } else if (isSepiaMode()) {
            out = mix(p.card, a, std::max(0.10, std::min(0.28, 0.10 + osd * 0.45)));
        } else {
            // 纸白 + 默认强调色时完全保留原色（palette 已给默认值，这里用于自定义色）
            out = mix(p.card, a, std::max(0.09, std::min(0.26, 0.09 + osd * 0.45)));
        }
    } else {
        double targetV = add + (od - 0.60) * (isDarkMode() ? 0.45 : 0.62);
        if (isDarkMode())
            targetV = std::max(0.50, std::min(0.95, targetV));
        else
            targetV = std::max(0.20, std::min(0.88, targetV));
        double targetS = std::max(0.22, std::min(0.85, asd * (osd / 0.68)));
        out.setHsvF(static_cast<float>(std::max(0.0, std::min(1.0, ahd))),
                    static_cast<float>(targetS), static_cast<float>(targetV));
    }
    out.setAlpha(orig.alpha());
    return out;
}

inline QColor transformColor(const QColor &orig, ColorRole role, const Palette &p)
{
    if (!orig.isValid())
        return orig;
    const bool dark = isDarkMode();
    const bool sepia = isSepiaMode();
    const bool defaultAccent = g_accent.name() == QLatin1String("#9a5f2f");

    if (isAccentFamily(orig)) {
        if (!dark && !sepia && defaultAccent && !g_highContrast)
            return orig;
        return mapAccentColor(orig, p);
    }

    if (g_highContrast) {
        // 归一到 0..1（orig.channel 是 0..255，不归一的话深色文字会被误判成亮色而变白）
        const double lum = (0.299 * orig.red() + 0.587 * orig.green() + 0.114 * orig.blue()) / 255.0;
        QColor out;
        if (dark) {
            if (role == ColorRole::Text)
                out = QColor(255, 255, 255);
            else if (role == ColorRole::Border)
                out = lum >= 0.45 ? QColor(0xb0, 0xb0, 0xb0) : QColor(0x8c, 0x8c, 0x8c);
            else
                out = lum >= 0.86 ? QColor(0, 0, 0)
                                  : (lum >= 0.68 ? QColor(0x1f, 0x1f, 0x1f)
                                                 : (lum >= 0.42 ? QColor(0x26, 0x26, 0x26) : QColor(0x0d, 0x0d, 0x0d)));
        } else {
            if (role == ColorRole::Text)
                out = lum >= 0.78 ? QColor(255, 255, 255)
                                  : (lum >= 0.42 ? QColor(0x26, 0x26, 0x26) : QColor(0, 0, 0));
            else if (role == ColorRole::Border)
                out = lum >= 0.72 ? QColor(0x5a, 0x5a, 0x5a) : QColor(0x14, 0x14, 0x14);
            else
                out = lum >= 0.93 ? QColor(255, 255, 255)
                                  : (lum >= 0.74 ? QColor(0xef, 0xef, 0xef)
                                                 : (lum >= 0.46 ? QColor(0xc8, 0xc8, 0xc8) : QColor(0, 0, 0)));
        }
        out.setAlpha(orig.alpha());
        return out;
    }

    float h = 0, s = 0, v = 0;
    orig.getHsvF(&h, &s, &v);
    QColor out = orig;

    if (dark) {
        if (role == ColorRole::Text) {
            if (v >= 0.72) {
                out.setHsvF(h, static_cast<float>(std::min(double(s) * 0.85, 0.35)),
                            static_cast<float>(std::max(0.80, std::min(0.98, double(v)))));
            } else {
                const double nv = 0.78 + (0.72 - v) * 0.18;
                out.setHsvF(h, static_cast<float>(std::min(double(s) * 0.8, 0.32)),
                            static_cast<float>(std::max(0.74, std::min(0.94, nv))));
            }
        } else if (role == ColorRole::Border) {
            const double nv = v >= 0.5 ? 0.20 + (1.0 - v) * 0.08 : 0.06 + v * 0.30;
            out.setHsvF(h, static_cast<float>(std::min(double(s) * 0.45, 0.18)),
                        static_cast<float>(std::max(0.10, std::min(0.34, nv))));
        } else {
            if (v >= 0.60) {
                const double nv = 0.082 + (std::max(0.60, std::min(1.0, double(v))) - 0.60) / 0.40 * 0.072;
                out.setHsvF(h, static_cast<float>(std::min(double(s) * 0.32, 0.12)),
                            static_cast<float>(std::max(0.075, std::min(0.16, nv))));
            } else {
                const double nv = 0.07 + v * 0.20;
                out.setHsvF(h, static_cast<float>(std::min(double(s) * 0.55, 0.28)),
                            static_cast<float>(std::max(0.06, std::min(0.22, nv))));
            }
        }
    } else if (sepia) {
        int r = orig.red(), g = orig.green(), b = orig.blue();
        r = std::min(255, qRound(r * 1.0 + 1));
        g = qRound(g * 0.985);
        b = qRound(b * 0.925);
        out = QColor(r, g, b);
    }
    out.setAlpha(orig.alpha());
    return out;
}

inline QString processQss(const QString &raw)
{
    const Palette p = palette();
    static const QRegularExpression declRe(QStringLiteral("([A-Za-z-]+)\\s*:\\s*([^;{}]+)([;}])"));
    static const QRegularExpression hexRe(QStringLiteral("#([0-9A-Fa-f]{6})\\b"));
    static const QRegularExpression rgbaRe(QStringLiteral("rgba\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*([0-9.]+)\\s*\\)"));
    static const QRegularExpression fontRe(QStringLiteral("(\\d+(?:\\.\\d+)?)px"));

    QString out;
    out.reserve(raw.size() + 128);
    int last = 0;
    auto it = declRe.globalMatch(raw);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += raw.mid(last, m.capturedStart() - last);
        const QString prop = m.captured(1).trimmed();
        QString val = m.captured(2);
        const QString term = m.captured(3);

        ColorRole role = ColorRole::Background;
        if (prop == QLatin1String("color") || prop == QLatin1String("selection-color")
            || prop == QLatin1String("color1") || prop == QLatin1String("color2")) {
            role = ColorRole::Text;
        } else if (prop.startsWith(QLatin1String("border")) || prop.startsWith(QLatin1String("outline"))) {
            role = ColorRole::Border;
        } else if (prop == QLatin1String("gridline-color")) {
            role = ColorRole::Border;
        }

        // 颜色重映射
        QString rebuilt;
        int hLast = 0;
        auto hit = hexRe.globalMatch(val);
        while (hit.hasNext()) {
            const QRegularExpressionMatch hm = hit.next();
            rebuilt += val.mid(hLast, hm.capturedStart() - hLast);
            const QColor orig(QStringLiteral("#") + hm.captured(1));
            rebuilt += transformColor(orig, role, p).name(QColor::HexRgb);
            hLast = hm.capturedEnd();
        }
        rebuilt += val.mid(hLast);
        val = rebuilt;

        // 半透明 rgba：暗色模式下把低透明度深色遮罩 / 浅色高光整体反过来，避免悬停态和滚动条消失
        if (val.contains(QLatin1String("rgba("))) {
            QString rv;
            int rLast = 0;
            auto rit = rgbaRe.globalMatch(val);
            while (rit.hasNext()) {
                const QRegularExpressionMatch rm = rit.next();
                rv += val.mid(rLast, rm.capturedStart() - rLast);
                const int rr = rm.captured(1).toInt();
                const int gg = rm.captured(2).toInt();
                const int bb = rm.captured(3).toInt();
                const double alpha = rm.captured(4).toDouble();
                double outAlpha = alpha;
                QColor base(rr, gg, bb);
                if (isDarkMode()) {
                    const int lum = (rr + gg + bb) / 3;
                    if (alpha < 0.70) {
                        // 半透明叠加层（hover / 滚动条）：暗底上改用浅暖色
                        base = lum < 128 ? QColor(0xee, 0xe8, 0xdc) : QColor(0x1c, 0x1a, 0x15);
                    } else {
                        base = transformColor(base, role, p);
                    }
                } else if (g_highContrast) {
                    if (alpha < 0.70) {
                        base = QColor(0, 0, 0);
                        outAlpha = std::max(alpha, 0.18);
                    } else {
                        base = transformColor(base, role, p);
                    }
                } else if (isSepiaMode()) {
                    base = transformColor(base, role, p);
                }
                rv += QStringLiteral("rgba(%1,%2,%3,%4)")
                          .arg(base.red()).arg(base.green()).arg(base.blue())
                          .arg(outAlpha);
                rLast = rm.capturedEnd();
            }
            rv += val.mid(rLast);
            val = rv;
        }

        // 界面字号缩放（基准 14px）
        if (prop == QLatin1String("font-size")) {
            const double scale = double(g_fontSize) / 14.0;
            QString fv;
            int fLast = 0;
            auto fit = fontRe.globalMatch(val);
            while (fit.hasNext()) {
                const QRegularExpressionMatch fm = fit.next();
                fv += val.mid(fLast, fm.capturedStart() - fLast);
                const int px = qMax(8, qRound(fm.captured(1).toDouble() * scale));
                fv += QString::number(px) + QStringLiteral("px");
                fLast = fm.capturedEnd();
            }
            fv += val.mid(fLast);
            val = fv;
        }

        out += prop + QStringLiteral(":") + val + term;
        last = m.capturedEnd();
    }
    out += raw.mid(last);
    return out;
}

/**
 * 所有弹出菜单（工具栏 / 右键 / 设置页下拉）共用这一套纸白圆角样式。
 * QMenu 是独立顶层 Popup 窗口，不继承主窗口 QSS；要真正裁出圆角还必须：
 *  - FramelessWindowHint + NoDropShadowWindowHint
 *  - WA_TranslucentBackground（圆角外的区域变透明，而不是露出黑色方角）
 * 统一走 polishMenu()，避免每个页面各写一份慢慢跑偏。
 */
inline QString menuStyle()
{
    return processQss(QStringLiteral(R"QSS(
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
    )QSS"));
}

inline void polishMenu(QMenu *menu)
{
    if (!menu)
        return;
    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    menu->setAttribute(Qt::WA_TranslucentBackground, true);
    menu->setStyleSheet(menuStyle());
}

// 记录控件原始 QSS，主题切换时可以按新配色重新处理，而不是在已处理过的深色值上二次映射
inline void setStyle(QWidget *w, const QString &raw)
{
    if (!w)
        return;
    w->setProperty("_mj_qss_raw", raw);
    w->setStyleSheet(processQss(raw));
}

inline void reloadStyle(QWidget *w)
{
    if (!w)
        return;
    const QVariant raw = w->property("_mj_qss_raw");
    if (raw.isValid())
        w->setStyleSheet(processQss(raw.toString()));
}

inline void refreshStyles(QWidget *root)
{
    if (!root)
        return;
    reloadStyle(root);
    const auto children = root->findChildren<QWidget *>();
    for (QWidget *child : children)
        reloadStyle(child);
}

} // namespace Theme
