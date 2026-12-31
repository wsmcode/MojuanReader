#pragma once

#include <QScrollArea>

class AppSettings;
class QLabel;
class QVBoxLayout;

/**
 * “设置”页面：
 *  - 左侧分类列表（通用 / 外观与主题 / 阅读 / 书架与分类 / 导入 / 隐私与高级）
 *  - 右侧详情卡片：点左侧分类会切换标题和设置行
 *  - 第 9 步先接入“通用 → 简介页展示方式”：当前页 / 弹窗 / 侧栏三选一，
 *    其中“当前页”已实现，“弹窗”“侧栏”先禁用占位，等后续步骤补上
 *  - 其余选项仍在第 12 步逐项接入
 */
class SettingsPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit SettingsPage(AppSettings *settings, QWidget *parent = nullptr);

private:
    void showCategory(int index);

    AppSettings *m_settings = nullptr;
    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailSub = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    int m_current = 0;
};
