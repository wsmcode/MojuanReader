#pragma once

#include <QList>
#include <QString>
#include <QtGlobal>

#include <optional>

/**
 * 数据层用到的纯数据结构（不依赖 Qt Widgets / SQL，只描述“一条数据长什么样”）。
 *
 * 约定：
 *  - 所有 id 用 qint64；0 表示“尚未入库 / 无关联”，DAO 写库时会转成 SQL NULL
 *  - 所有时间戳统一用 Unix 秒（qint64），界面层需要显示时再本地化
 *  - 漫画和小说共用 Book，通过 BookType 区分
 */

enum class BookType { Comic, Novel };
enum class FileKind { Folder, Zip, Cbz, Txt, Epub, Other };
enum class FileStatus { Ok, Missing, Broken };
enum class CollectionKind { Unordered, Ordered };

// ---- 枚举 <-> 数据库里存的字符串 ----

inline QString toDbString(BookType t)
{
    return t == BookType::Novel ? QStringLiteral("novel") : QStringLiteral("comic");
}
inline BookType bookTypeFromString(const QString &s)
{
    return s == QLatin1String("novel") ? BookType::Novel : BookType::Comic;
}

inline QString toDbString(FileKind k)
{
    switch (k) {
    case FileKind::Folder: return QStringLiteral("folder");
    case FileKind::Zip:    return QStringLiteral("zip");
    case FileKind::Cbz:    return QStringLiteral("cbz");
    case FileKind::Txt:    return QStringLiteral("txt");
    case FileKind::Epub:   return QStringLiteral("epub");
    default:               return QStringLiteral("other");
    }
}
inline FileKind fileKindFromString(const QString &s)
{
    if (s == QLatin1String("folder")) return FileKind::Folder;
    if (s == QLatin1String("zip"))    return FileKind::Zip;
    if (s == QLatin1String("cbz"))    return FileKind::Cbz;
    if (s == QLatin1String("txt"))    return FileKind::Txt;
    if (s == QLatin1String("epub"))   return FileKind::Epub;
    return FileKind::Other;
}

inline QString toDbString(FileStatus st)
{
    switch (st) {
    case FileStatus::Missing: return QStringLiteral("missing");
    case FileStatus::Broken:  return QStringLiteral("broken");
    default:                  return QStringLiteral("ok");
    }
}
inline FileStatus fileStatusFromString(const QString &s)
{
    if (s == QLatin1String("missing")) return FileStatus::Missing;
    if (s == QLatin1String("broken"))  return FileStatus::Broken;
    return FileStatus::Ok;
}

inline QString toDbString(CollectionKind k)
{
    return k == CollectionKind::Ordered ? QStringLiteral("ordered") : QStringLiteral("unordered");
}
inline CollectionKind collectionKindFromString(const QString &s)
{
    return s == QLatin1String("ordered") ? CollectionKind::Ordered : CollectionKind::Unordered;
}

// ---- 实体结构 ----

/** 书架上的一个条目：漫画或小说 */
struct Book
{
    qint64 id = 0;
    BookType type = BookType::Comic;
    QString title;
    QString originalTitle;
    QString author;
    QString description;
    QString coverPath;          // 封面缓存图片的本地路径（空表示还没有封面）
    QString publishedOn;        // 出版时间，字符串（如 "2024-05"，允许只填到年月）
    QString sourceKey = QStringLiteral("local"); // 来源标识：local 本地；以后多平台用（预留）
    int favoriteLevel = 0;      // 收藏 / 评分：0 未收藏，1~5 星标等级
    CollectionKind episodeKind = CollectionKind::Ordered;   // 分集排列方式：有序（可调序）/ 无序（按原顺序）
    // 文件与元数据不符标记（重新检测 / 更改位置时记录，只做提醒，不拦截阅读）：
    // 0 = 无；1 = 元数据不符（页数 / 章节数不同或与另一本书内容相同，用户可忽略）；2 = 书名不符（严重，不可忽略）
    int sourceMismatch = 0;
    QString sourceMismatchPath;    // 被标记的候选文件位置
    QString sourceMismatchNote;    // 候选文件解析出的标题
    QString sourceMismatchDetail;  // 具体不符项说明（用于提示条）
    qint64 createdAt = 0;
    qint64 updatedAt = 0;
};

/** 一本书的封面库条目（自动提取 / 手动指定 / 从漫画页提取）；当前生效封面仍存在 books.cover_path */
struct BookCover
{
    qint64 id = 0;
    qint64 bookId = 0;
    QString path;                         // 封面缓存图片路径（书库 covers/ 下）
    QString source = QStringLiteral("manual"); // auto 自动提取 / manual 手动指定 / page 从漫画页提取
    int pageIndex = 0;                    // source == page / auto 时对应漫画页号（1 起）
    qint64 createdAt = 0;
    int sortOrder = 0;
};

/** 条目关联的一个文件 / 文件夹 / 压缩包 / 小说文本 */
struct BookFile
{
    qint64 id = 0;
    qint64 bookId = 0;
    QString path;
    FileKind kind = FileKind::Other;
    qint64 fileSize = 0;
    qint64 modifiedAt = 0;
    QString md5;                // 导入时算好，用于去重
    int sortOrder = 0;
    FileStatus status = FileStatus::Ok;
    qint64 addedAt = 0;
};

/** 章节 / 分卷：小说章节必用，漫画也可以拿来存分卷或分话 */
struct Chapter
{
    qint64 id = 0;
    qint64 bookId = 0;
    qint64 fileId = 0;          // 可空：属于哪个 BookFile
    int indexNo = 0;            // 从 0 或 1 开始由调用方约定，DAO 原样存
    QString title;
    int wordCount = 0;
    // 漫画分集独立保存的元数据：合并为分集 / 拆出为独立书籍时互相恢复，不丢每集自己的标题和简介
    QString description;
    QString author;
    QString originalTitle;
    QString publishedOn;
};

/** 某本书当前的阅读进度（每本最多一条） */
struct ReadingProgress
{
    qint64 bookId = 0;
    qint64 fileId = 0;
    qint64 chapterId = 0;
    int pageIndex = 0;          // 漫画：当前页索引；小说也可不用
    int pageCount = 0;          // 漫画：总页数
    int chapterIndex = 0;       // 小说：当前章节序号
    double position = 0.0;      // 章节内位置 0.0~1.0（卷轴 / 小说滚动位置）
    double percent = 0.0;       // 整本进度 0.0~100.0
    bool finished = false;
    qint64 updatedAt = 0;
};

/** 一次阅读事件（历史记录 / 阅读统计的原始数据） */
struct HistoryEntry
{
    qint64 id = 0;
    qint64 bookId = 0;
    qint64 startedAt = 0;
    qint64 endedAt = 0;
    qint64 durationSeconds = 0;
    QString detail;             // 例如 "第 12 话" / "第 18 章"
    double percent = 0.0;       // 读到时的整本进度
};

/** 历史记录列表用：阅读事件 + 关联条目信息 */
struct HistoryItem
{
    HistoryEntry entry;
    QString bookTitle;
    BookType bookType = BookType::Comic;
};

/** 按天聚合的阅读时长（阅读统计用） */
struct DailyReadingStat
{
    QString day;                // 本地日期 "yyyy-MM-dd"
    qint64 seconds = 0;
    int sessions = 0;
};

/** 按书籍聚合的阅读时长（月报常读作品 / 排行用） */
struct ReadingBookStat
{
    qint64 bookId = 0;
    QString title;
    BookType type = BookType::Comic;
    qint64 seconds = 0;
    int sessions = 0;
};

/** 待读清单的一行 */
struct ReadingListItem
{
    qint64 bookId = 0;
    int sortOrder = 0;
    qint64 addedAt = 0;
};

/** 标签：作者 / 类型 / 分级 / 自定义 */
struct Tag
{
    qint64 id = 0;
    QString name;
    QString kind = QStringLiteral("custom");
    qint64 createdAt = 0;
};

/** 合集：无序合集 / 有序合集（有序合集用 collection_books.sort_order + label 表示第几卷） */
struct Collection
{
    qint64 id = 0;
    QString name;
    CollectionKind kind = CollectionKind::Unordered;
    qint64 parentId = 0;
    qint64 createdAt = 0;
};

/** 合集内的一条书目标（有序合集按 sortOrder 排序，label 例如“第 2 卷”） */
struct CollectionEntry
{
    qint64 bookId = 0;
    int sortOrder = 0;
    QString label;
};

/** 收藏夹（树形） */
struct FavoriteFolder
{
    qint64 id = 0;
    qint64 parentId = 0;
    QString name;
    int sortOrder = 0;
};

/** 手动分类（树形，动态分类以后由查询实现） */
struct Category
{
    qint64 id = 0;
    qint64 parentId = 0;
    QString name;
    int sortOrder = 0;
};

/** 书架查询返回的一行：条目 + 阅读进度 + 文件数 + 阅读次数 / 总大小 */
struct BookSummary
{
    Book book;
    double percent = 0.0;
    bool finished = false;
    qint64 lastReadAt = 0;
    int fileCount = 0;
    int readCount = 0;          // reading_history 里的阅读事件数
    qint64 totalSize = 0;       // book_files.file_size 之和（字节）
};

/** 书架 / 搜索查询条件（BookDao::list） */
struct ShelfQuery
{
    enum class Sort {
        UpdatedDesc,     // 最近更新（默认）
        CreatedDesc,     // 最近添加
        TitleAsc,        // 标题 A-Z
        PublishedDesc,   // 出版时间新->旧
        FavoriteDesc,    // 收藏级别高->低
        LastReadDesc,    // 最近阅读
        ReadCountDesc,   // 阅读次数多->少
        FileSizeDesc,    // 文件大小大->小
    };
    enum class ReadState { Any, Unread, Reading, Finished };

    std::optional<BookType> type;  // 空 = 漫画 + 小说都要
    QString search;                // 标题 / 原标题 / 作者 / 简介 模糊匹配
    qint64 tagId = 0;              // 限定某个标签（单选旧接口，保留兼容）
    QList<qint64> tagIds;          // 多标签筛选（与 tagId 叠加；空表示不按标签筛）
    bool tagMatchAll = true;       // true = 同时拥有全部选中标签（AND）；false = 拥有任一即可（OR）
    ReadState readState = ReadState::Any; // 阅读状态筛选
    qint64 collectionId = 0;       // 限定某个合集
    qint64 categoryId = 0;         // 限定某个手动分类
    qint64 favoriteFolderId = 0;   // 限定某个收藏夹
    bool favoriteOnly = false;     // 只看收藏（favorite_level > 0 或在收藏夹里）
    int minFavoriteLevel = 0;      // 最低评分级别（0 不限；3 = 三星及以上，用于动态分类）
    Sort sort = Sort::UpdatedDesc;
    int limit = -1;                // -1 = 不限制
    int offset = 0;
};
