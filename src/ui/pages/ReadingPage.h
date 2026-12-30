#pragma once

#include <QScrollArea>

/**
 * “阅读”页面（启动页）——第 5 步只搭骨架：
 *  - 顶部类型筛选（全部 / 漫画 / 小说）：给小说留出和漫画同等的位置
 *  - 继续阅读：3 张占位卡片（2 漫画 + 1 小说）
 *  - 待读清单 / 阅读历史：两张并排的占位面板
 *  - 阅读统计：占位柱状图
 * 页面本身是一个滚动区：内容向下滚动时会穿过毛玻璃工具栏和标题栏下方。
 * 里面全是占位数据，第 10 步接入真实数据后替换。
 */
class ReadingPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit ReadingPage(QWidget *parent = nullptr);
};
