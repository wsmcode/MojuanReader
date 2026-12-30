#pragma once

#include <QScrollArea>

class QLabel;
class QVBoxLayout;

/**
 * “设置”页面——第 5 步只搭结构：
 *  - 左侧分类列表（通用 / 外观与主题 / 阅读 / 书架与分类 / 导入 / 隐私与高级）
 *  - 右侧详情卡片：点左侧分类会切换标题和占位设置行
 *  - 真正的选项与开关在第 12 步逐项接入
 */
class SettingsPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *parent = nullptr);

private:
    void showCategory(int index);

    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailSub = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    int m_current = 0;
};
