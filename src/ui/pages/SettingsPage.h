#pragma once

#include <QHash>
#include <QScrollArea>
#include <QString>
#include <QStringList>

class AppSettings;
class QLabel;
class QLayout;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * “设置”页面：
 *  - 左侧分类列表（通用 / 外观与主题 / 阅读 / 标签 / 书架与分类 / 导入 / 隐私与高级）
 *  - 右侧详情卡片：点左侧分类会切换标题和设置行
 *  - 已接入：
 *      · 通用 → 简介页展示方式（当前页 / 弹窗 / 侧栏三选一，弹窗与侧栏禁用占位）
 *      · 标签 → 从漫画 / 小说各自的标签大池（TagCatalog）里勾出固定“标签小池”，
 *        存 AppSettings 的 ui/tagPoolComic / ui/tagPoolNovel；简介页点「添加」时只显示这个小池，
 *        后续“按标签筛选”也复用同一套固定小池；支持恢复默认
 *  - 其余选项仍在第 12 步逐项接入
 */
class SettingsPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit SettingsPage(AppSettings *settings, QWidget *parent = nullptr);

private:
    void showCategory(int index);
    void buildTagPoolSettings();
    QStringList currentSmallPool() const;
    void setCurrentSmallPool(const QStringList &tags);
    void refreshSmallPoolUi();
    void toggleSmallPoolTag(const QString &name, bool checked);
    void removeSmallPoolTag(const QString &name);
    void resetSmallPoolToDefault();

    AppSettings *m_settings = nullptr;
    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailSub = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    int m_current = 0;

    // “标签”分类的界面状态
    QString m_tagPoolKind = QStringLiteral("comic");
    QHash<QString, QPushButton *> m_tagPoolButtons;
    QWidget *m_smallPoolPreviewHost = nullptr;
    QLayout *m_smallPoolPreviewLayout = nullptr;
    QLabel *m_smallPoolCount = nullptr;
};
