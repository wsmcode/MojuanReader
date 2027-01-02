#include "PaperDialog.h"

#include "Theme.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>
#include "L10n.h"

namespace {

constexpr int kShadowMargin = 16;
constexpr int kCardPaddingX = 20;
constexpr int kCardPaddingTop = 10;
constexpr int kCardPaddingBottom = 16;
constexpr qreal kCardRadius = 12.0;

QPushButton *makeDialogButton(const QString &text, PaperDialog::ButtonKind kind, QWidget *parent)
{
    auto *btn = new QPushButton(text, parent);
    btn->setObjectName(kind == PaperDialog::Primary ? QStringLiteral("DialogPrimary")
                                                    : QStringLiteral("DialogSecondary"));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFocusPolicy(Qt::StrongFocus);
    btn->setFixedHeight(30);
    btn->setMinimumWidth(76);
    return btn;
}

} // namespace

PaperDialog::PaperDialog(QWidget *parent, const QString &title)
    : QDialog(parent)
{
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setWindowTitle(title);
    setSizeGripEnabled(false);
    Theme::setStyle(this, styleSheet());

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(kShadowMargin + kCardPaddingX, kShadowMargin + kCardPaddingTop,
                              kShadowMargin + kCardPaddingX, kShadowMargin + kCardPaddingBottom);
    outer->setSpacing(8);

    // ---------- 标题行：和主窗口一样无系统边框，自绘标题文字与关闭按钮 ----------
    auto *titleRow = new QWidget(this);
    m_titleRow = titleRow;
    titleRow->setFixedHeight(28);
    auto *titleLayout = new QHBoxLayout(titleRow);
    titleLayout->setContentsMargins(0, 0, 0, 0);
    titleLayout->setSpacing(8);

    m_titleLabel = new QLabel(title, titleRow);
    m_titleLabel->setObjectName(QStringLiteral("DialogTitle"));
    titleLayout->addWidget(m_titleLabel, 1);

    auto *closeBtn = new QPushButton(QStringLiteral("\uE8BB"), titleRow);
    closeBtn->setObjectName(QStringLiteral("DialogClose"));
    closeBtn->setFixedSize(28, 28);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setFocusPolicy(Qt::NoFocus);
    closeBtn->setToolTip(L10n::ui(QStringLiteral("关闭")));
    titleLayout->addWidget(closeBtn);
    outer->addWidget(titleRow);

    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);

    // 标题区可拖动整个弹窗（主窗口式无边框体验）
    titleRow->installEventFilter(this);
    m_titleLabel->installEventFilter(this);

    m_body = new QVBoxLayout;
    m_body->setContentsMargins(0, 0, 0, 0);
    m_body->setSpacing(10);
    outer->addLayout(m_body, 1);
}

QString PaperDialog::styleSheet()
{
    return QStringLiteral(R"QSS(
        QDialog { background: transparent; }
        QLabel { color: #1c1a15; font-family: "Microsoft YaHei UI"; font-size: 12px; background: transparent; }
        QLabel#DialogTitle { color: #2a2721; font-size: 13px; font-weight: 600; }
        QLabel#DialogHeading { color: #1c1a15; font-size: 14px; font-weight: 600; }
        QLabel#DialogText { color: #1c1a15; font-size: 13px; }
        QLabel#DialogHint { color: #8c8578; font-size: 12px; }
        QLineEdit {
            border: 1px solid #e1dcd0; background: #fffdf8; color: #1c1a15;
            border-radius: 7px; padding: 6px 9px; font-size: 12px; min-height: 20px;
            selection-background-color: #e4d2bd; selection-color: #1c1a15;
        }
        QLineEdit:focus { border: 1px solid #b08a62; background: #fffefb; }
        QPushButton#DialogPrimary {
            border: 1px solid #9a5f2f; background: #9a5f2f; color: #fffaf2;
            border-radius: 7px; padding: 5px 18px; font-size: 12px; font-weight: 600;
        }
        QPushButton#DialogPrimary:hover { background: #865127; border-color: #865127; }
        QPushButton#DialogPrimary:pressed { background: #77461f; border-color: #77461f; }
        QPushButton#DialogPrimary:disabled { background: #d2c3b1; border-color: #d2c3b1; color: #f8f3ea; }
        QPushButton#DialogPrimary:focus { border: 2px solid #3b2a18; }
        QPushButton#DialogSecondary:focus { border: 2px solid #9a5f2f; background: #fffdf8; }
        QPushButton#DialogSecondary {
            border: 1px solid #e1dcd0; background: #fbfaf6; color: #1c1a15;
            border-radius: 7px; padding: 5px 18px; font-size: 12px;
        }
        QPushButton#DialogSecondary:hover { background: #f1eee6; }
        QPushButton#DialogSecondary:pressed { background: #ece8dd; }
        QPushButton#DialogSecondary:disabled { border-color: #ebe6dc; background: #f6f3ec; color: #b3ab9d; }
        QPushButton#DialogClose {
            border: none; background: transparent; color: #4a453b;
            font-family: "Segoe MDL2 Assets"; font-size: 10px; border-radius: 6px; padding: 0;
        }
        QPushButton#DialogClose:hover { background: #e81123; color: #ffffff; }
        QPushButton#DialogClose:pressed { background: #c50f1f; color: #ffffff; }
        QListWidget#DialogList {
            border: 1px solid #e1dcd0; border-radius: 8px; background: #fffdf8; padding: 4px;
            color: #1c1a15; font-size: 12px; outline: 0;
        }
        QListWidget#DialogList::item { padding: 7px 8px; border-radius: 5px; }
        QListWidget#DialogList::item:hover { background: #f4eee3; }
        QListWidget#DialogList::item:selected { background: #f0e4d5; color: #6f4724; }
        QScrollArea#DialogScroll { border: 1px solid #e1dcd0; border-radius: 8px; background: #fffdf8; }
        QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }
        QScrollBar::handle:vertical { background: rgba(28,26,21,0.22); border-radius: 3px; min-height: 24px; }
        QScrollBar::handle:vertical:hover { background: rgba(28,26,21,0.38); }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    )QSS");
}

QPushButton *PaperDialog::addActionButton(const QString &text, ButtonKind kind)
{
    QPushButton *btn = makeDialogButton(text, kind, this);
    m_body->addWidget(btn, 0, Qt::AlignRight);
    return btn;
}

QPushButton *PaperDialog::addFooter(const QString &cancelText, const QString &acceptText,
                                    ButtonKind acceptKind)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    if (!cancelText.isEmpty()) {
        QPushButton *cancelBtn = makeDialogButton(cancelText, Secondary, this);
        connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
        row->addWidget(cancelBtn);
    }
    QPushButton *acceptBtn = makeDialogButton(acceptText, acceptKind, this);
    acceptBtn->setDefault(true);
    connect(acceptBtn, &QPushButton::clicked, this, &QDialog::accept);
    row->addWidget(acceptBtn);
    m_body->addSpacing(2);
    m_body->addLayout(row);
    return acceptBtn;
}

void PaperDialog::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF card = QRectF(rect()).adjusted(kShadowMargin, kShadowMargin,
                                                -kShadowMargin, -kShadowMargin);

    // 柔和投影：多层极淡的圆角矩形叠加，边缘自然渐隐（分层透明窗口无法依赖系统阴影）
    for (int i = kShadowMargin; i >= 1; --i) {
        const qreal t = qreal(i) / qreal(kShadowMargin);
        const int alpha = qRound(26.0 * (1.0 - t) * (1.0 - t));
        if (alpha <= 0)
            continue;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(38, 29, 17, alpha));
        const qreal grow = qreal(i) * 0.7;
        p.drawRoundedRect(card.adjusted(-grow, -grow + 2.0, grow, grow + 2.0),
                          kCardRadius + grow, kCardRadius + grow);
    }

    // 纸白圆角卡片 + 细描边（与主窗口、菜单同一套纸白 + 墨色 + 赭石棕）
    p.setPen(QPen(QColor(0xdd, 0xd6, 0xc7), 1.0));
    p.setBrush(Theme::card());
    p.drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), kCardRadius, kCardRadius);
}

void PaperDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    adjustSize();

    // 居中到父窗口；父窗口不在同一屏时夹到当前屏幕可用区域里
    QPoint center;
    if (QWidget *owner = parentWidget() ? parentWidget()->window() : nullptr)
        center = owner->frameGeometry().center();
    else if (QScreen *scr = QGuiApplication::primaryScreen())
        center = scr->availableGeometry().center();

    int x = center.x() - width() / 2;
    int y = center.y() - height() / 2;
    if (QScreen *scr = QGuiApplication::screenAt(center) ? QGuiApplication::screenAt(center)
                                                         : QGuiApplication::primaryScreen()) {
        const QRect avail = scr->availableGeometry();
        x = qBound(avail.left(), x, qMax(avail.left(), avail.right() - width() + 1));
        y = qBound(avail.top(), y, qMax(avail.top(), avail.bottom() - height() + 1));
    }
    move(x, y);
}

bool PaperDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_titleRow || watched == m_titleLabel) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                m_dragging = true;
                m_dragOffset = me->globalPosition().toPoint() - frameGeometry().topLeft();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_dragging) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->buttons() & Qt::LeftButton) {
                move(me->globalPosition().toPoint() - m_dragOffset);
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            m_dragging = false;
        }
    }
    return QDialog::eventFilter(watched, event);
}

QString PaperDialog::getText(QWidget *parent, const QString &title, const QString &label,
                             bool *okOut, const QString &initial)
{
    PaperDialog dialog(parent, title);
    dialog.setFixedWidth(kShadowMargin * 2 + 380);

    auto *labelWidget = new QLabel(label, &dialog);
    labelWidget->setObjectName(QStringLiteral("DialogText"));
    labelWidget->setWordWrap(true);
    dialog.bodyLayout()->addWidget(labelWidget);

    auto *edit = new QLineEdit(&dialog);
    edit->setText(initial);
    edit->selectAll();
    dialog.bodyLayout()->addWidget(edit);

    dialog.addFooter(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("确定")));
    connect(edit, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
    edit->setFocus();

    const bool ok = dialog.exec() == QDialog::Accepted;
    if (okOut)
        *okOut = ok;
    return ok ? edit->text().trimmed() : QString();
}

QString PaperDialog::getPassword(QWidget *parent, const QString &title, const QString &label,
                                 bool *okOut, bool confirmMode, const QString &confirmLabel)
{
    PaperDialog dialog(parent, title);
    dialog.setFixedWidth(kShadowMargin * 2 + 380);

    auto *labelWidget = new QLabel(label, &dialog);
    labelWidget->setObjectName(QStringLiteral("DialogText"));
    labelWidget->setWordWrap(true);
    dialog.bodyLayout()->addWidget(labelWidget);

    auto *edit = new QLineEdit(&dialog);
    edit->setEchoMode(QLineEdit::Password);
    edit->setMaxLength(64);
    dialog.bodyLayout()->addWidget(edit);

    QLineEdit *confirmEdit = nullptr;
    if (confirmMode) {
        auto *confirmLab = new QLabel(confirmLabel.isEmpty() ? L10n::ui(QStringLiteral("再次输入以确认"))
                                                             : confirmLabel,
                                      &dialog);
        confirmLab->setObjectName(QStringLiteral("DialogHint"));
        confirmLab->setWordWrap(true);
        dialog.bodyLayout()->addWidget(confirmLab);
        confirmEdit = new QLineEdit(&dialog);
        confirmEdit->setEchoMode(QLineEdit::Password);
        confirmEdit->setMaxLength(64);
        dialog.bodyLayout()->addWidget(confirmEdit);
    }

    dialog.addFooter(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("确定")));
    connect(edit, &QLineEdit::returnPressed, &dialog, [&dialog, confirmEdit] {
        if (confirmEdit && confirmEdit->text().isEmpty())
            confirmEdit->setFocus();
        else
            dialog.accept();
    });
    if (confirmEdit)
        connect(confirmEdit, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
    edit->setFocus();

    QString result;
    bool ok = false;
    while (dialog.exec() == QDialog::Accepted) {
        const QString p1 = edit->text();
        if (confirmEdit && p1 != confirmEdit->text()) {
            information(&dialog, L10n::ui(QStringLiteral("两次输入不一致")), L10n::ui(QStringLiteral("请重新输入两次相同的密码。")));
            edit->clear();
            confirmEdit->clear();
            continue;
        }
        if (p1.isEmpty())
            continue;
        result = p1;
        ok = true;
        break;
    }
    if (okOut)
        *okOut = ok;
    return ok ? result : QString();
}

int PaperDialog::getChoice(QWidget *parent, const QString &title, const QString &label,
                           const QStringList &items)
{
    if (items.isEmpty())
        return -1;
    PaperDialog dialog(parent, title);
    dialog.setFixedWidth(kShadowMargin * 2 + 400);

    auto *labelWidget = new QLabel(label, &dialog);
    labelWidget->setObjectName(QStringLiteral("DialogText"));
    labelWidget->setWordWrap(true);
    dialog.bodyLayout()->addWidget(labelWidget);

    auto *list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("DialogList"));
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setMinimumHeight(qMin(280, items.size() * 34 + 10));
    list->setMaximumHeight(280);
    list->setFocusPolicy(Qt::NoFocus);
    list->addItems(items);
    list->setCurrentRow(0);
    dialog.bodyLayout()->addWidget(list);

    dialog.addFooter(L10n::ui(QStringLiteral("取消")), L10n::ui(QStringLiteral("确定")));
    connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog](QListWidgetItem *) {
        dialog.accept();
    });

    if (dialog.exec() != QDialog::Accepted)
        return -1;
    return list->currentRow();
}

bool PaperDialog::confirm(QWidget *parent, const QString &title, const QString &text,
                          const QString &informative, const QString &okText, bool danger)
{
    Q_UNUSED(danger)
    PaperDialog dialog(parent, title);
    dialog.setFixedWidth(kShadowMargin * 2 + 400);

    auto *textLabel = new QLabel(text, &dialog);
    textLabel->setObjectName(QStringLiteral("DialogText"));
    textLabel->setWordWrap(true);
    dialog.bodyLayout()->addWidget(textLabel);

    if (!informative.isEmpty()) {
        auto *infoLabel = new QLabel(informative, &dialog);
        infoLabel->setObjectName(QStringLiteral("DialogHint"));
        infoLabel->setWordWrap(true);
        dialog.bodyLayout()->addWidget(infoLabel);
    }

    dialog.addFooter(L10n::ui(QStringLiteral("取消")),
                     okText.isEmpty() ? L10n::ui(QStringLiteral("确定")) : okText, Primary);
    return dialog.exec() == QDialog::Accepted;
}

void PaperDialog::information(QWidget *parent, const QString &title, const QString &text)
{
    PaperDialog dialog(parent, title);
    dialog.setFixedWidth(kShadowMargin * 2 + 400);

    auto *textLabel = new QLabel(text, &dialog);
    textLabel->setObjectName(QStringLiteral("DialogText"));
    textLabel->setWordWrap(true);
    dialog.bodyLayout()->addWidget(textLabel);

    dialog.addFooter(QString(), L10n::ui(QStringLiteral("知道了")), Primary);
    dialog.exec();
}
