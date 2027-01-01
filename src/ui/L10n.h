#pragma once

#include "../import/MetadataTools.h"

#include <QHash>
#include <QString>

// 界面文字简繁切换（第 21 步）：
// - 只转换界面里的静态文案（通过 L10n::ui 包装），书籍标题、作者、标签等用户数据保持原样；
// - 语言在启动时由 AppSettings::uiLanguage() 决定，切换后重启生效；
// - 使用 Windows 自带的中文映射（与书架「简繁」按钮一致），不依赖额外词典。
namespace L10n {

enum class Language {
    Simplified,
    Traditional
};

inline Language g_language = Language::Simplified;
inline QHash<QString, QString> g_cache;

inline void setLanguage(const QString &code)
{
    g_language = (code == QLatin1String("zh-Hant") || code == QLatin1String("traditional")
                  || code == QLatin1String("trad"))
            ? Language::Traditional
            : Language::Simplified;
    g_cache.clear();
}

inline Language language()
{
    return g_language;
}

inline bool isTraditional()
{
    return g_language == Language::Traditional;
}

inline QString ui(const QString &text)
{
    if (g_language == Language::Simplified || text.isEmpty())
        return text;
    const auto it = g_cache.constFind(text);
    if (it != g_cache.constEnd())
        return it.value();
    const QString converted = MetadataTools::toTraditional(text);
    const QString result = converted.isEmpty() ? text : converted;
    g_cache.insert(text, result);
    return result;
}

} // namespace L10n
