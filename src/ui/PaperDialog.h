#pragma once

#include <QDialog>
#include <QPoint>
#include <QString>
#include <QStringList>

class QLabel;
class QPushButton;
class QVBoxLayout;

/**
 * 应用内所有弹窗共用的纸白对话框：
 *  - 无系统标题栏，圆角纸白卡片 + 自绘柔和投影，与主窗口同色同圆角；
 *  - 自带统一样式的标题行、关闭按钮和底部按钮（主按钮赭石棕 / 次按钮纸白描边）；
 *  - 输入框、选择列表、确认与提示均在这里提供静态入口，页面不再各写一份 QSS。
 * 系统原生的文件 / 文件夹选择框（QFileDialog）仍遵循系统规范，不在此列。
 */
class PaperDialog : public QDialog
{
    Q_OBJECT
public:
    enum ButtonKind { Secondary, Primary };

    explicit PaperDialog(QWidget *parent, const QString &title);

    /** 正文区域（标题行下方）：把自定义内容加到这里 */
    QVBoxLayout *bodyLayout() const { return m_body; }

    /** 在末尾追加一个按钮（不自动连接 accept/reject） */
    QPushButton *addActionButton(const QString &text, ButtonKind kind = Secondary);

    /** 在末尾追加右对齐的“取消 + 确认”按钮行；acceptText 为空时只加确认。返回确认按钮 */
    QPushButton *addFooter(const QString &cancelText, const QString &acceptText,
                           ButtonKind acceptKind = Primary);

    /** 全局纸白弹窗样式（需要附加自定义样式时可直接拼接） */
    static QString styleSheet();

    /** 单行文本输入框；取消时返回空字符串 */
    static QString getText(QWidget *parent, const QString &title, const QString &label,
                           bool *okOut = nullptr, const QString &initial = QString());

    /** 密码输入框（圆点掩码）；confirmMode 为真时要求输入两次并一致，取消/校验失败返回空字符串 */
    static QString getPassword(QWidget *parent, const QString &title, const QString &label,
                               bool *okOut = nullptr, bool confirmMode = false,
                               const QString &confirmLabel = QString());

    /** 单选列表；返回选中下标，取消返回 -1 */
    static int getChoice(QWidget *parent, const QString &title, const QString &label,
                         const QStringList &items);

    /** 确认弹窗；返回是否点了确认按钮 */
    static bool confirm(QWidget *parent, const QString &title, const QString &text,
                        const QString &informative = QString(),
                        const QString &okText = QString(), bool danger = false);

    /** 只有“知道了”按钮的提示弹窗 */
    static void information(QWidget *parent, const QString &title, const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QVBoxLayout *m_body = nullptr;
    QWidget *m_titleRow = nullptr;
    QLabel *m_titleLabel = nullptr;
    QPoint m_dragOffset;
    bool m_dragging = false;
};
