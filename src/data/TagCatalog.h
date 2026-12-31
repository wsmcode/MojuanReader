#pragma once

#include "Models.h"

#include <QList>
#include <QString>
#include <QStringList>

/**
 * 现成的标签池（第 9 步 UI 改版新增）：
 *  - 漫画、小说各一套，按“题材 / 风格 / 设定 / 篇幅与状态”等分组
 *  - 只作为界面里的候选标签展示，不提前写进数据库；用户点了某个标签时，
 *    BookDetailPage 才通过 OrganizationDao::ensureTag(name, "genre") 懒创建并关联该书
 *  - 自定义标签仍走 kind="custom"
 */
namespace TagCatalog {

struct Group
{
    QString title;
    QStringList tags;
};

inline QList<Group> groupsFor(BookType type)
{
    if (type == BookType::Novel) {
        return {
            { QStringLiteral("题材"), {
                  QStringLiteral("玄幻"), QStringLiteral("奇幻"), QStringLiteral("武侠"),
                  QStringLiteral("仙侠"), QStringLiteral("都市"), QStringLiteral("现实"),
                  QStringLiteral("历史"), QStringLiteral("军事"), QStringLiteral("科幻"),
                  QStringLiteral("末世"), QStringLiteral("悬疑"), QStringLiteral("推理"),
                  QStringLiteral("恐怖"), QStringLiteral("言情"), QStringLiteral("竞技") } },
            { QStringLiteral("设定"), {
                  QStringLiteral("异世界"), QStringLiteral("穿越"), QStringLiteral("重生"),
                  QStringLiteral("系统"), QStringLiteral("无限流"), QStringLiteral("克苏鲁"),
                  QStringLiteral("校园"), QStringLiteral("青春"), QStringLiteral("职场"),
                  QStringLiteral("冒险") } },
            { QStringLiteral("风格"), {
                  QStringLiteral("日常"), QStringLiteral("治愈"), QStringLiteral("致郁"),
                  QStringLiteral("搞笑"), QStringLiteral("吐槽"), QStringLiteral("群像"),
                  QStringLiteral("成长"), QStringLiteral("纯爱"), QStringLiteral("热血"),
                  QStringLiteral("轻小说") } },
            { QStringLiteral("篇幅与状态"), {
                  QStringLiteral("短篇"), QStringLiteral("中篇"), QStringLiteral("长篇"),
                  QStringLiteral("完结"), QStringLiteral("连载"), QStringLiteral("经典") } },
        };
    }
    return {
        { QStringLiteral("题材"), {
              QStringLiteral("热血"), QStringLiteral("冒险"), QStringLiteral("奇幻"),
              QStringLiteral("科幻"), QStringLiteral("恋爱"), QStringLiteral("校园"),
              QStringLiteral("悬疑"), QStringLiteral("推理"), QStringLiteral("恐怖"),
              QStringLiteral("运动"), QStringLiteral("历史"), QStringLiteral("战争"),
              QStringLiteral("美食"), QStringLiteral("音乐") } },
        { QStringLiteral("风格"), {
              QStringLiteral("日常"), QStringLiteral("搞笑"), QStringLiteral("治愈"),
              QStringLiteral("致郁"), QStringLiteral("感动"), QStringLiteral("群像"),
              QStringLiteral("成长"), QStringLiteral("战斗"), QStringLiteral("异世界"),
              QStringLiteral("机甲"), QStringLiteral("职场"), QStringLiteral("竞技") } },
        { QStringLiteral("形式"), {
              QStringLiteral("少年"), QStringLiteral("青年"), QStringLiteral("少女"),
              QStringLiteral("四格"), QStringLiteral("条漫"), QStringLiteral("黑白"),
              QStringLiteral("全彩"), QStringLiteral("同人"), QStringLiteral("独立作品") } },
        { QStringLiteral("篇幅与状态"), {
              QStringLiteral("短篇"), QStringLiteral("中篇"), QStringLiteral("长篇"),
              QStringLiteral("完结"), QStringLiteral("连载"), QStringLiteral("经典") } },
    };
}

/** 把标签池拍平成一组名字（测试或后续搜索标签池时用） */
inline QStringList allTagsFor(BookType type)
{
    QStringList result;
    const QList<Group> groups = groupsFor(type);
    for (const Group &group : groups)
        result.append(group.tags);
    return result;
}

} // namespace TagCatalog
