#pragma once

#include "../../data/TagCatalog.h"

#include <QHash>
#include <QScrollArea>
#include <QString>
#include <QStringList>

class AppSettings;
class QFrame;
class QLabel;
class QLayout;
class QLineEdit;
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
 *        · 大池支持新建自定义分组、往自定义分组【以及内置分组】里添加 / 删除自定义标签、删除自定义分组；
 *          挂在内置分组下的自定义标签同样存在 ui/tagBigPoolCustomComic / ui/tagBigPoolCustomNovel（JSON）；
 *          大池右上角也有「恢复默认」，清空自定义分组 / 标签（小池里残留的自定义标签一并剔除）
 *  - 其余选项仍在第 12 步逐项接入
 */
class SettingsPage : public QScrollArea
{
    Q_OBJECT
public:
    explicit SettingsPage(AppSettings *settings, QWidget *parent = nullptr);

    // 快捷键在别的页面改了设置（如 Ctrl+Shift+P 隐私模式）后，重画当前设置分类，保持开关状态同步
    void refreshCurrentCategory();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void healChipEdge(QWidget *chip);
    void healPreviewRegion();
    void showCategory(int index);
    void buildTagPoolSettings();
    void reloadTagCategory();
    QStringList currentSmallPool() const;
    void setCurrentSmallPool(const QStringList &tags);
    void refreshSmallPoolUi();
    void toggleSmallPoolTag(const QString &name, bool checked);
    void removeSmallPoolTag(const QString &name);
    void resetSmallPoolToDefault();

    // 标签大池：自定义分组 / 标签
    BookType currentBookType() const;
    TagCatalog::Groups currentCustomGroups() const;
    void setCurrentCustomGroups(const TagCatalog::Groups &groups);
    void showTagMessage(const QString &text);
    void createCustomGroup();
    void deleteCustomGroup(const QString &groupTitle);
    void beginAddCustomTag(const QString &groupTitle);
    void cancelAddCustomTag();
    void commitAddCustomTag(const QString &groupTitle);
    void removeCustomTag(const QString &groupTitle, const QString &tagName);
    void resetBigPoolToDefault();

    AppSettings *m_settings = nullptr;
    QFrame *m_detailCard = nullptr;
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
    QLabel *m_tagMessage = nullptr;
    QLineEdit *m_newGroupEdit = nullptr;
    QLineEdit *m_customTagEdit = nullptr;
    QString m_addingTagGroup;   // 正在给哪个自定义分组添加标签（空 = 没展开输入行）
};
