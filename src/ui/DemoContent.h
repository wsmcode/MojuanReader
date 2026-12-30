#pragma once

#include <QWidget>

/**
 * 演示用的滚动占位内容：只为展示“毛玻璃吸顶标题栏”——
 * 往下滚时，这些占位卡片会从标题栏下面穿过去，被标题栏糊成毛玻璃。
 * 等真实页面（阅读 / 书架）做好后，把本文件删掉即可。
 */
class DemoContent : public QWidget
{
    Q_OBJECT
public:
    explicit DemoContent(QWidget *parent = nullptr);
};
