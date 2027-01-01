#pragma once

#include <QPixmap>
#include <QWidget>

/**
 * 封面控件（书架卡片 / 简介页共用）：
 *  - 有真实封面图时：圆角裁剪后等比铺满（居中裁切），并描一圈细线；
 *  - 没有封面或路径无效时：退回纸白淡出占位封面——暖调淡色 -> 纸白的竖向渐变 + 居中宋体大字。
 * 外框圆角由本控件自己按圆角矩形裁剪。
 */
class CoverPlaceholder : public QWidget
{
    Q_OBJECT
public:
    explicit CoverPlaceholder(const QString &title, QWidget *parent = nullptr);

    void setTitle(const QString &title);
    QString title() const { return m_title; }

    // 设置真实封面（传空 QPixmap 则退回占位封面）
    void setCoverPixmap(const QPixmap &pixmap);
    bool hasCoverImage() const { return !m_cover.isNull(); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void paintPlaceholder(QPainter &p, qreal radius);
    const QPixmap &scaledCover() const;

    QString m_title;
    int m_tintIndex = 0;   // 按标题稳定地挑一个暖调淡色，让封面有细微差别
    QPixmap m_cover;
    // 第 22 步性能优化：按控件尺寸缓存缩放结果，悬停 / 焦点重绘时不重复 SmoothTransformation
    mutable QPixmap m_scaledCover;
    mutable QSize m_scaledFor;
    mutable qint64 m_scaledSource = 0;
};
