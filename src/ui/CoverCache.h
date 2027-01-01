#pragma once

#include <QPixmap>
#include <QString>

/**
 * 封面原图的内存 LRU 缓存（第 22 步）：
 *  - 书架 / 阅读页 / 简介页多次重建卡片时避免重复读盘解码同一个封面；
 *  - 键包含路径 + 文件大小 + 修改时间，封面文件被替换后自动失效；
 *  - 上限 64 MB（按像素字节数计成本），超出后按 LRU 淘汰；
 *  - 只缓存解码后的原图，控件内的按尺寸缩放结果由 CoverPlaceholder 自己缓存。
 */
namespace CoverCache {

// 读取封面文件；不存在 / 解码失败返回空 QPixmap，不污染缓存
QPixmap load(const QString &path);

void clear();
int count();          // 当前缓存条目数（测试 / 诊断用）
qint64 costKb();      // 当前占用（KB）

} // namespace CoverCache
