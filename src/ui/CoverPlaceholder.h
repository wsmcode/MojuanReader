#pragma once

#include <QWidget>

/**
 * 占位封面（第 5 步骨架用，后面提取到真实封面后会被图片替换）：
 *  - 统一浅色纸白：暖调淡色 -> 纸白的竖向渐变，再叠一层底部纸白淡出
 *  - 居中大字标题（宋体），不画任何手绘图案
 * 外框圆角由本控件自己按圆角矩形裁剪。
 */
class CoverPlaceholder : public QWidget
{
    Q_OBJECT
public:
    explicit CoverPlaceholder(const QString &title, QWidget *parent = nullptr);

    void setTitle(const QString &title);
    QString title() const { return m_title; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
    int m_tintIndex = 0;   // 按标题稳定地挑一个暖调淡色，让封面有细微差别
};
