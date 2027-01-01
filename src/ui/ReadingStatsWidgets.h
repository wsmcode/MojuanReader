#pragma once

#include <QDate>
#include <QHash>
#include <QVector>
#include <QWidget>

/**
 * 阅读统计自绘控件（第 20 步）：
 *  - HeatmapWidget：近 12 个月阅读热力图（按周对齐的 7 行 × 53 列方格），悬停显示当天日期与时长；
 *  - HourDistributionWidget：24 小时阅读时段分布柱状图，悬停显示该小时时长与占比。
 * 颜色全部走 Theme 动态取色，随主题 / 强调色实时变化。
 */
class HeatmapWidget : public QWidget
{
    Q_OBJECT
public:
    explicit HeatmapWidget(QWidget *parent = nullptr);

    // startMonday 必须是周一；endDate 通常是今天，之后的日期不绘制
    void setData(const QDate &startMonday, const QDate &endDate,
                 const QHash<QDate, qint64> &secondsByDay);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct CellLayout
    {
        int left = 26;
        int top = 19;
        int cell = 12;
        int gap = 3;
        int columns = 0;
    };
    CellLayout cellLayout() const;
    QRect cellRect(int column, int row, const CellLayout &layout) const;
    int levelFor(qint64 seconds) const;
    QColor colorForLevel(int level) const;

    QDate m_start;
    QDate m_end;
    QHash<QDate, qint64> m_seconds;
    qint64 m_maxSeconds = 0;
    int m_hoverColumn = -1;
    int m_hoverRow = -1;
    QWidget *m_tip = nullptr;
};

class HourDistributionWidget : public QWidget
{
    Q_OBJECT
public:
    explicit HourDistributionWidget(QWidget *parent = nullptr);

    void setData(const QVector<qint64> &hours);
    QSize sizeHint() const override;

    qint64 totalSeconds() const;
    qint64 peakHourSeconds() const;
    int peakHour() const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    int hourAt(const QPoint &pos) const;
    QRect barsRect() const;

    QVector<qint64> m_hours;
    qint64 m_total = 0;
    qint64 m_peak = 0;
    int m_peakHour = -1;
    int m_hoverHour = -1;
    QWidget *m_tip = nullptr;
};
