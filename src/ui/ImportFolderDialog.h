#pragma once

#include "PaperDialog.h"
#include "../import/ImportFolderAnalyzer.h"

#include <QList>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QWidget;
class QVBoxLayout;
class ImportCheckRow;
class ImportModeCard;

enum class FolderImportMode {
    Episodes,         // 合并为一本漫画的多分集
    Group,            // 每项独立成书，全部归入同一个书架分组
    SubfolderGroups,  // 按顶层子文件夹分别建分组，根目录项目独立
    Singles           // 每项独立成书，不建分组
};

struct FolderImportPlan
{
    FolderImportMode mode = FolderImportMode::Singles;
    QString name;                     // 合集名 / 分组名（按需）
    QList<FolderImportItem> items;    // 当前勾选的项目，保持分析结果的自然顺序

    QStringList paths() const
    {
        QStringList out;
        out.reserve(items.size());
        for (const FolderImportItem &item : items)
            out.append(item.path);
        return out;
    }
};

/**
 * 「导入文件夹」分析结果弹窗：
 *  - 展示自动识别出的漫画压缩包 / 漫画图片文件夹 / TXT 小说，可逐项勾选或全选
 *  - 提供 分集导入 / 归入同一分组 / 按子文件夹分组 / 批量单本导入 四种方式
 *  - 按所选内容和文件夹结构给出默认方式；不可用的方式置灰并说明原因
 *  - 与 PaperDialog 一致的无边框纸白圆角样式，不混用系统控件外观
 */
class ImportFolderDialog : public PaperDialog
{
    Q_OBJECT
public:
    explicit ImportFolderDialog(QWidget *parent, const FolderImportAnalysis &analysis);

    FolderImportPlan plan() const { return m_plan; }

    static bool getPlan(QWidget *parent, const FolderImportAnalysis &analysis, FolderImportPlan *planOut);

private:
    void updateSummaryHeader();
    void updateSelectionState();
    void updateNameRow();
    void selectAll(bool checked);
    void setMode(FolderImportMode mode);
    void tryAccept();

    QList<FolderImportItem> selectedItems() const;
    bool episodesAvailable(QString *reason = nullptr) const;
    bool subfoldersAvailable(QString *reason = nullptr) const;
    FolderImportMode recommendedMode() const;

    FolderImportAnalysis m_analysis;
    FolderImportPlan m_plan;
    FolderImportMode m_mode = FolderImportMode::Singles;
    bool m_syncing = false;

    QLabel *m_summaryLabel = nullptr;
    QLabel *m_skippedLabel = nullptr;
    QLabel *m_listHeader = nullptr;
    QPushButton *m_selectAllBtn = nullptr;
    QScrollArea *m_scroll = nullptr;
    QList<ImportCheckRow *> m_rows;
    ImportModeCard *m_episodesCard = nullptr;
    ImportModeCard *m_groupCard = nullptr;
    ImportModeCard *m_subfolderCard = nullptr;
    ImportModeCard *m_singlesCard = nullptr;
    QWidget *m_nameRow = nullptr;
    QLabel *m_nameLabel = nullptr;
    QLineEdit *m_nameEdit = nullptr;
    QPushButton *m_acceptBtn = nullptr;
};
