#pragma once

#include "Models.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

/**
 * 标签目录（第 9 步修订 + 大池自定义扩展）：
 *  - groupsFor(type)：漫画 / 小说各自的“内置标签大池”，收录一百多个常用标签，分题材 / 设定 / 风格 / 形式 / 篇幅等组
 *  - 大池还支持用户追加“自定义分组”和“自定义标签”：自定义分组只存名字与本组标签，
 *    内置分组与内置标签保持只读；自定义大池存 AppSettings 的 ui/tagBigPoolCustomComic / ui/tagBigPoolCustomNovel（JSON）
 *  - 设置页「标签」分类里展示合并后的整座大池，用户从中勾出固定“标签小池”
 *    （存 AppSettings 的 ui/tagPoolComic / ui/tagPoolNovel）；小池可以包含大池里的自定义标签
 *  - 简介页默认只显示这本书已有的标签；点「添加」时才显示设置里配置好的小池，另留一个每本书专属的自定义标签入口
 *  - 大池只作为候选目录，不写进数据库；真正点选某本书的标签时，BookDetailPage 才用
 *    OrganizationDao::ensureTag(name, "genre" / "custom") 懒创建并关联
 */
namespace TagCatalog {

struct Group
{
    QString title;
    QStringList tags;
    bool custom = false;   // true = 用户在设置页新建的自定义分组（内置分组固定为 false）
};

using Groups = QList<Group>;

/** 标签大池（设置页配置小池用；后续按标签筛选也复用这套目录） */
inline QList<Group> groupsFor(BookType type)
{
    if (type == BookType::Novel) {
        return {
            { QStringLiteral("题材"), {
                  QStringLiteral("玄幻"), QStringLiteral("奇幻"), QStringLiteral("武侠"),
                  QStringLiteral("仙侠"), QStringLiteral("都市"), QStringLiteral("现实"),
                  QStringLiteral("历史"), QStringLiteral("军事"), QStringLiteral("科幻"),
                  QStringLiteral("末世"), QStringLiteral("悬疑"), QStringLiteral("推理"),
                  QStringLiteral("恐怖"), QStringLiteral("惊悚"), QStringLiteral("言情"),
                  QStringLiteral("竞技"), QStringLiteral("游戏"), QStringLiteral("体育"),
                  QStringLiteral("娱乐"), QStringLiteral("职场"), QStringLiteral("商战"),
                  QStringLiteral("校园"), QStringLiteral("青春"), QStringLiteral("乡村") } },
            { QStringLiteral("设定"), {
                  QStringLiteral("异世界"), QStringLiteral("穿越"), QStringLiteral("重生"),
                  QStringLiteral("系统"), QStringLiteral("无限流"), QStringLiteral("克苏鲁"),
                  QStringLiteral("灵气复苏"), QStringLiteral("废土"), QStringLiteral("星际"),
                  QStringLiteral("蒸汽朋克"), QStringLiteral("赛博朋克"), QStringLiteral("魔法"),
                  QStringLiteral("修仙"), QStringLiteral("神话"), QStringLiteral("妖怪"),
                  QStringLiteral("超能力"), QStringLiteral("时间循环"), QStringLiteral("平行世界"),
                  QStringLiteral("梦境"), QStringLiteral("虚拟现实") } },
            { QStringLiteral("情感与向"), {
                  QStringLiteral("纯爱"), QStringLiteral("百合"), QStringLiteral("耽美"),
                  QStringLiteral("无CP"), QStringLiteral("后宫"), QStringLiteral("逆后宫"),
                  QStringLiteral("乙女"), QStringLiteral("男性向"), QStringLiteral("女性向"),
                  QStringLiteral("群像"), QStringLiteral("甜宠"), QStringLiteral("虐恋"),
                  QStringLiteral("破镜重圆"), QStringLiteral("先婚后爱"), QStringLiteral("青梅竹马"),
                  QStringLiteral("欢喜冤家") } },
            { QStringLiteral("风格"), {
                  QStringLiteral("日常"), QStringLiteral("治愈"), QStringLiteral("致郁"),
                  QStringLiteral("搞笑"), QStringLiteral("吐槽"), QStringLiteral("轻松"),
                  QStringLiteral("严肃"), QStringLiteral("热血"), QStringLiteral("黑暗"),
                  QStringLiteral("史诗"), QStringLiteral("文艺"), QStringLiteral("意识流"),
                  QStringLiteral("反转"), QStringLiteral("慢热"), QStringLiteral("爽文"),
                  QStringLiteral("沙雕") } },
            { QStringLiteral("形式"), {
                  QStringLiteral("轻小说"), QStringLiteral("网文"), QStringLiteral("实体书"),
                  QStringLiteral("短篇集"), QStringLiteral("系列作"), QStringLiteral("同人"),
                  QStringLiteral("独立作品"), QStringLiteral("书信体"), QStringLiteral("日记体"),
                  QStringLiteral("群像剧"), QStringLiteral("单元剧"), QStringLiteral("长篇连载"),
                  QStringLiteral("短篇小说"), QStringLiteral("微小说") } },
            { QStringLiteral("篇幅与状态"), {
                  QStringLiteral("短篇"), QStringLiteral("中篇"), QStringLiteral("长篇"),
                  QStringLiteral("超长篇"), QStringLiteral("完结"), QStringLiteral("连载"),
                  QStringLiteral("暂停更新"), QStringLiteral("经典"), QStringLiteral("新作"),
                  QStringLiteral("番外") } },
            { QStringLiteral("地区"), {
                  QStringLiteral("日轻"), QStringLiteral("国轻"), QStringLiteral("欧美奇幻"),
                  QStringLiteral("韩文"), QStringLiteral("中文原创"), QStringLiteral("翻译作品") } },
            { QStringLiteral("受众"), {
                  QStringLiteral("少年"), QStringLiteral("青年"), QStringLiteral("少女"),
                  QStringLiteral("全年龄"), QStringLiteral("成人向"), QStringLiteral("大众"),
                  QStringLiteral("文学向") } },
            { QStringLiteral("主题"), {
                  QStringLiteral("友情"), QStringLiteral("亲情"), QStringLiteral("家庭"),
                  QStringLiteral("成长"), QStringLiteral("冒险"), QStringLiteral("恋爱喜剧"),
                  QStringLiteral("失恋"), QStringLiteral("旅行"), QStringLiteral("田园"),
                  QStringLiteral("美食"), QStringLiteral("古代"), QStringLiteral("民国"),
                  QStringLiteral("近未来"), QStringLiteral("远未来"), QStringLiteral("生存"),
                  QStringLiteral("追梦"), QStringLiteral("救赎") } },
        };
    }
    return {
        { QStringLiteral("题材"), {
              QStringLiteral("热血"), QStringLiteral("冒险"), QStringLiteral("战斗"),
              QStringLiteral("奇幻"), QStringLiteral("科幻"), QStringLiteral("恋爱"),
              QStringLiteral("校园"), QStringLiteral("悬疑"), QStringLiteral("推理"),
              QStringLiteral("恐怖"), QStringLiteral("惊悚"), QStringLiteral("运动"),
              QStringLiteral("竞技"), QStringLiteral("历史"), QStringLiteral("战争"),
              QStringLiteral("美食"), QStringLiteral("音乐"), QStringLiteral("职场"),
              QStringLiteral("日常"), QStringLiteral("搞笑"), QStringLiteral("治愈") } },
        { QStringLiteral("设定"), {
              QStringLiteral("异世界"), QStringLiteral("穿越"), QStringLiteral("重生"),
              QStringLiteral("末世"), QStringLiteral("废土"), QStringLiteral("赛博朋克"),
              QStringLiteral("蒸汽朋克"), QStringLiteral("魔法"), QStringLiteral("修仙"),
              QStringLiteral("武侠"), QStringLiteral("机甲"), QStringLiteral("怪兽"),
              QStringLiteral("超能力"), QStringLiteral("克苏鲁"), QStringLiteral("神话"),
              QStringLiteral("妖怪"), QStringLiteral("灵气复苏"), QStringLiteral("模拟经营") } },
        { QStringLiteral("风格"), {
              QStringLiteral("致郁"), QStringLiteral("感动"), QStringLiteral("成长"),
              QStringLiteral("群像"), QStringLiteral("纯爱"), QStringLiteral("百合"),
              QStringLiteral("耽美"), QStringLiteral("后宫"), QStringLiteral("逆后宫"),
              QStringLiteral("乙女"), QStringLiteral("黑暗"), QStringLiteral("猎奇"),
              QStringLiteral("轻松"), QStringLiteral("严肃"), QStringLiteral("史诗"),
              QStringLiteral("文艺") } },
        { QStringLiteral("受众"), {
              QStringLiteral("少年"), QStringLiteral("青年"), QStringLiteral("少女"),
              QStringLiteral("男性向"), QStringLiteral("女性向"), QStringLiteral("全年龄"),
              QStringLiteral("儿童"), QStringLiteral("成人向"), QStringLiteral("同人") } },
        { QStringLiteral("形式"), {
              QStringLiteral("四格"), QStringLiteral("条漫"), QStringLiteral("页漫"),
              QStringLiteral("黑白"), QStringLiteral("全彩"), QStringLiteral("单行本"),
              QStringLiteral("短篇集"), QStringLiteral("独立作品"), QStringLiteral("同人志"),
              QStringLiteral("网络漫画"), QStringLiteral("杂志连载"), QStringLiteral("绘本") } },
        { QStringLiteral("画风"), {
              QStringLiteral("萌系"), QStringLiteral("写实"), QStringLiteral("Q版"),
              QStringLiteral("水墨"), QStringLiteral("厚涂"), QStringLiteral("赛璐璐"),
              QStringLiteral("复古"), QStringLiteral("极简"), QStringLiteral("抽象"),
              QStringLiteral("像素") } },
        { QStringLiteral("篇幅与状态"), {
              QStringLiteral("短篇"), QStringLiteral("中篇"), QStringLiteral("长篇"),
              QStringLiteral("超长篇"), QStringLiteral("完结"), QStringLiteral("连载"),
              QStringLiteral("休刊"), QStringLiteral("腰斩"), QStringLiteral("经典"),
              QStringLiteral("新作") } },
        { QStringLiteral("地区"), {
              QStringLiteral("日漫"), QStringLiteral("国漫"), QStringLiteral("韩漫"),
              QStringLiteral("欧美漫"), QStringLiteral("港漫"), QStringLiteral("台漫"),
              QStringLiteral("其他地区") } },
        { QStringLiteral("主题"), {
              QStringLiteral("青春"), QStringLiteral("友情"), QStringLiteral("亲情"),
              QStringLiteral("家庭"), QStringLiteral("恋爱喜剧"), QStringLiteral("失恋"),
              QStringLiteral("旅行"), QStringLiteral("田园"), QStringLiteral("都市传说"),
              QStringLiteral("怪谈"), QStringLiteral("时间循环"), QStringLiteral("游戏"),
              QStringLiteral("偶像"), QStringLiteral("魔法少女") } },
    };
}

/** 默认的固定标签小池（用户还没在设置页改过时使用） */
inline QStringList defaultSmallPool(BookType type)
{
    if (type == BookType::Novel) {
        return {
            QStringLiteral("玄幻"), QStringLiteral("奇幻"), QStringLiteral("仙侠"),
            QStringLiteral("科幻"), QStringLiteral("悬疑"), QStringLiteral("推理"),
            QStringLiteral("言情"), QStringLiteral("异世界"), QStringLiteral("穿越"),
            QStringLiteral("重生"), QStringLiteral("日常"), QStringLiteral("治愈"),
        };
    }
    return {
        QStringLiteral("热血"), QStringLiteral("冒险"), QStringLiteral("战斗"),
        QStringLiteral("奇幻"), QStringLiteral("科幻"), QStringLiteral("恋爱"),
        QStringLiteral("校园"), QStringLiteral("悬疑"), QStringLiteral("日常"),
        QStringLiteral("搞笑"), QStringLiteral("治愈"), QStringLiteral("完结"),
    };
}

namespace Detail {

inline bool containsName(const QStringList &list, const QString &name)
{
    for (const QString &item : list) {
        if (item.compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

inline int indexOfTitle(const Groups &groups, const QString &title)
{
    for (int i = 0; i < groups.size(); ++i) {
        if (groups.at(i).title.compare(title, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

} // namespace Detail

/** 内置分组名（只含内置，不含自定义） */
inline QStringList builtinGroupTitles(BookType type)
{
    QStringList result;
    for (const Group &group : groupsFor(type))
        result.append(group.title);
    return result;
}

/** 内置大池里的全部标签（不含自定义分组里的标签） */
inline QStringList allTagsFor(BookType type)
{
    QStringList result;
    const Groups groups = groupsFor(type);
    for (const Group &group : groups)
        result.append(group.tags);
    return result;
}

inline bool isBuiltinGroup(BookType type, const QString &title)
{
    return Detail::containsName(builtinGroupTitles(type), title.trimmed());
}

inline bool isBuiltinTag(BookType type, const QString &name)
{
    return Detail::containsName(allTagsFor(type), name.trimmed());
}

/**
 * 归一“自定义大池”：
 *  - 分组名 / 标签名去首尾空白，跳过空值
 *  - 允许用内置分组名作为标题：表示“往这个内置分组里追加自定义标签”，归一后合并进对应内置组；
 *    内置分组只用来挂追加的标签，删光后不保留空壳（不能靠同名分组复制内置标签）
 *  - 标签不能与内置标签重复，也不能跨分组重复（忽略大小写）
 *  - 允许空的自定义分组（用户可以先建分组，再慢慢往里加标签）
 */
inline Groups normalizeCustomGroups(const Groups &raw, BookType type)
{
    const QStringList builtinGroups = builtinGroupTitles(type);
    const QStringList builtinTags = allTagsFor(type);
    Groups result;
    QStringList seenTags;

    for (const Group &rawGroup : raw) {
        const QString title = rawGroup.title.trimmed();
        if (title.isEmpty())
            continue;
        int index = Detail::indexOfTitle(result, title);
        if (index < 0) {
            Group g;
            g.title = title;
            g.custom = true;
            result.append(g);
            index = result.size() - 1;
        }
        for (const QString &rawTag : rawGroup.tags) {
            const QString tag = rawTag.trimmed();
            if (tag.isEmpty())
                continue;
            if (Detail::containsName(builtinTags, tag) || Detail::containsName(seenTags, tag))
                continue;
            result[index].tags.append(tag);
            seenTags.append(tag);
        }
    }
    for (int i = result.size() - 1; i >= 0; --i) {
        const QString &title = result.at(i).title;
        bool isBuiltinTitle = false;
        for (const QString &builtinTitle : builtinGroups) {
            if (title.compare(builtinTitle, Qt::CaseInsensitive) == 0) {
                isBuiltinTitle = true;
                break;
            }
        }
        if (isBuiltinTitle && result.at(i).tags.isEmpty())
            result.removeAt(i);
    }
    for (Group &g : result) {
        for (const QString &builtinTitle : builtinGroups) {
            if (g.title.compare(builtinTitle, Qt::CaseInsensitive) == 0) {
                g.title = builtinTitle;   // 统一成内置分组的规范写法
                break;
            }
        }
    }
    return result;
}

/** 内置大池在前、自定义分组在后；挂在内置分组名下的自定义标签会追加到对应内置分组的末尾 */
inline Groups mergedGroupsFor(BookType type, const Groups &custom)
{
    Groups result = groupsFor(type);
    const Groups cleanCustom = normalizeCustomGroups(custom, type);
    for (const Group &group : cleanCustom) {
        const int builtinIndex = Detail::indexOfTitle(result, group.title);
        if (builtinIndex >= 0) {
            result[builtinIndex].tags.append(group.tags);
        } else {
            Group g = group;
            g.custom = true;
            result.append(g);
        }
    }
    return result;
}

/** 把内置大池与自定义大池拍平成一组名字（校验 / 归一小池 / 后续搜索标签池时用） */
inline QStringList allTagsFor(BookType type, const Groups &custom)
{
    QStringList result;
    const Groups merged = mergedGroupsFor(type, custom);
    for (const Group &group : merged)
        result.append(group.tags);
    return result;
}

/**
 * 把任意来源的标签列表归一到“大池内的顺序 + 去重 + 去空”：
 *  - 顺序：内置大池顺序在前，自定义大池顺序在后
 *  - 设置里存过的小池如果被手改脏、重复、含未知标签，读出来时自动清理
 *  - 小池只允许包含大池（内置 + 自定义）里的标签；简介页每本书临时添加的自定义标签不进固定小池
 */
inline QStringList normalizeSelected(const QStringList &wanted, BookType type,
                                     const Groups &custom = {})
{
    QSet<QString> wantedSet;
    for (const QString &raw : wanted) {
        const QString clean = raw.trimmed();
        if (!clean.isEmpty())
            wantedSet.insert(clean);
    }
    QStringList result;
    const QStringList all = allTagsFor(type, custom);
    for (const QString &tag : all) {
        if (wantedSet.contains(tag))
            result.append(tag);
    }
    return result;
}

/** 自定义大池序列化为紧凑 JSON 数组：[{"title":"我的收藏","tags":["想重看"]}] */
inline QString serializeCustomGroups(const Groups &custom)
{
    QJsonArray array;
    for (const Group &group : custom) {
        const QString title = group.title.trimmed();
        if (title.isEmpty())
            continue;
        QJsonObject obj;
        obj.insert(QStringLiteral("title"), title);
        QJsonArray tags;
        for (const QString &tag : group.tags) {
            const QString clean = tag.trimmed();
            if (!clean.isEmpty())
                tags.append(clean);
        }
        obj.insert(QStringLiteral("tags"), tags);
        array.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

/** 解析并归一自定义大池；非法 JSON / 非数组一律当作空（回到内置大池） */
inline Groups deserializeCustomGroups(const QString &json, BookType type)
{
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray())
        return {};
    Groups raw;
    const QJsonArray array = doc.array();
    for (const QJsonValue &value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject obj = value.toObject();
        Group group;
        group.title = obj.value(QStringLiteral("title")).toString();
        group.custom = true;
        const QJsonArray tags = obj.value(QStringLiteral("tags")).toArray();
        for (const QJsonValue &tag : tags) {
            if (tag.isString())
                group.tags.append(tag.toString());
        }
        raw.append(group);
    }
    return normalizeCustomGroups(raw, type);
}

} // namespace TagCatalog
