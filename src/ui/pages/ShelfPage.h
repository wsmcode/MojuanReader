#pragma once

#include <QScrollArea>

/**
 * “书架”页面——第 5 步只搭网格骨架：
 *  - 15 张占位书卡（漫画 + 小说都有，小说用淡赭石角标区分）
 *  - 封面统一用 CoverPlaceholder：浅色纸白淡出 + 居中大字
 *  - 导入、网格/列表切换、排序、筛选等操作放在顶部工具栏里（目前是占位按钮）
 *  - 内容区限宽 1000px 居中：窗口拉宽后封面不会变成横向大图
 */
class ShelfPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit ShelfPage(QWidget *parent = nullptr);
};
