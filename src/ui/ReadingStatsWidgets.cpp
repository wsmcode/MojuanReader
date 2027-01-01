#include "ReadingStatsWidgets.h"

#include "Theme.h"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QtMath>

#include <algorithm>
#include "L10n.h"

namespace {

QString durationText(qint64 seconds)
{
    if (seconds <= 0)
        return L10n::ui(QStringLiteral("0 分钟"));
    if (seconds < 60)
        return L10n::ui(QStringLiteral("%1 秒")).arg(seconds);
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return L10n::ui(QStringLiteral("%1 分钟")).arg(minutes);
    const qint64 hours = minutes / 60;
    const qint64 rest = minutes % 60;
    return rest > 0 ? L10n::ui(QStringLiteral("%1 小时 %2 分")).arg(hours).arg(rest)
                    : L10n::ui(QStringLiteral("%1 小时")).arg(hours);
}

int scaledFontPx(int basePx)
{
    return qMax(8, qRound(basePx * double(Theme::g_fontSize) / 14.0));
}

QFont scaledFont(const QWidget *widget, int basePx, bool bold = false)
{
    QFont f = widget->font();
    f.setPixelSize(scaledFontPx(basePx));
    f.setBold(bold);
    return f;
}

// 与纸白/暖纸/夜墨主题一致的自绘悬停提示，替换系统原生白色提示框
class ChartTooltip : public QWidget
{
public:
    ChartTooltip()
        : QWidget(nullptr, Qt::ToolTip | Qt::FramelessWindowHint)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    void setTipText(const QString &text)
    {
        m_text = text;
        QFont f = font();
        f.setPixelSize(scaledFontPx(11));
        const QFontMetrics fm(f);
        resize(fm.horizontalAdvance(text) + 24, fm.height() + 14);
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(Theme::withAlpha(Theme::ink(), 55), 1));
        p.setBrush(Theme::ink());
        p.drawRoundedRect(r, 7, 7);
        p.setFont(scaledFont(this, 11));
        p.setPen(Theme::paper());
        p.drawText(rect().adjusted(0, 0, 0, -1), Qt::AlignCenter, m_text);
    }

private:
    QString m_text;
};

void showChartTip(QWidget *&tip, const QPoint &globalPos, const QString &text)
{
    ChartTooltip *t = static_cast<ChartTooltip *>(tip);
    if (!t) {
        t = new ChartTooltip();
        tip = t;
    }
    t->setTipText(text);
    QScreen *screen = QGuiApplication::screenAt(globalPos);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = screen ? screen->availableGeometry() : QRect();
    int x = globalPos.x() + 14;
    int y = globalPos.y() + 18;
    if (avail.isValid()) {
        if (x + t->width() > avail.right() - 6)
            x = globalPos.x() - t->width() - 12;
        if (y + t->height() > avail.bottom() - 6)
            y = globalPos.y() - t->height() - 10;
        x = qMax(avail.left() + 6, x);
        y = qMax(avail.top() + 6, y);
    }
    t->move(x, y);
    t->show();
    t->raise();
}

void hideChartTip(QWidget *&tip)
{
    if (tip)
        tip->hide();
}

} // namespace

// ======================= HeatmapWidget =======================

HeatmapWidget::HeatmapWidget(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(174);
    setAttribute(Qt::WA_Hover, true);
}

void HeatmapWidget::setData(const QDate &startMonday, const QDate &endDate,
                            const QHash<QDate, qint64> &secondsByDay)
{
    m_start = startMonday;
    m_end = endDate;
    m_seconds = secondsByDay;
    m_maxSeconds = 0;
    for (auto it = m_seconds.constBegin(); it != m_seconds.constEnd(); ++it) {
        if (it.key() < m_start || it.key() > m_end)
            continue;
        m_maxSeconds = qMax(m_maxSeconds, it.value());
    }
    m_hoverColumn = -1;
    m_hoverRow = -1;
    update();
}

QSize HeatmapWidget::sizeHint() const
{
    return QSize(900, 174);
}

HeatmapWidget::CellLayout HeatmapWidget::cellLayout() const
{
    CellLayout l;
    if (!m_start.isValid() || !m_end.isValid() || m_end < m_start)
        return l;
    l.columns = m_start.daysTo(m_end) / 7 + 1;
    const int available = qMax(0, width() - l.left - 4);
    const int fit = l.columns > 0 ? (available - l.gap * (l.columns - 1)) / l.columns : l.cell;
    l.cell = qBound(7, fit, 14);
    return l;
}

QRect HeatmapWidget::cellRect(int column, int row, const CellLayout &layout) const
{
    const int x = layout.left + column * (layout.cell + layout.gap);
    const int y = layout.top + row * (layout.cell + layout.gap);
    return QRect(x, y, layout.cell, layout.cell);
}

int HeatmapWidget::levelFor(qint64 seconds) const
{
    if (seconds <= 0 || m_maxSeconds <= 0)
        return 0;
    const double ratio = double(seconds) / double(m_maxSeconds);
    const int level = 1 + int(std::floor(std::min(0.9999, ratio) * 4.0));
    return qBound(1, level, 5);
}

QColor HeatmapWidget::colorForLevel(int level) const
{
    if (level <= 0)
        return Theme::wash();
    if (level >= 5)
        return Theme::accent();
    const QColor soft = Theme::mix(Theme::card(), Theme::accentSoft(), 0.85);
    const double t = 0.20 + (level - 1) * 0.18;
    return Theme::mix(soft, Theme::accent(), t);
}

void HeatmapWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const CellLayout l = cellLayout();
    if (l.columns <= 0)
        return;

    // 星期标签：一 / 三 / 五 / 日
    p.setFont(scaledFont(this, 9));
    p.setPen(Theme::muted());
    const QStringList weekdays = { L10n::ui(QStringLiteral("一")), L10n::ui(QStringLiteral("三")),
                                   L10n::ui(QStringLiteral("五")), L10n::ui(QStringLiteral("日")) };
    const int weekdayRows[] = { 0, 2, 4, 6 };
    for (int i = 0; i < 4; ++i) {
        const QRect r = cellRect(0, weekdayRows[i], l);
        p.drawText(QRect(0, r.top() - 1, l.left - 7, l.cell + 2),
                   Qt::AlignRight | Qt::AlignVCenter, weekdays.at(i));
    }

    // 月份标签：在包含每月 1 号的那一周标月份，太近则跳过避免重叠
    p.setFont(scaledFont(this, 9));
    int lastLabelRight = -1000;
    for (int c = 0; c < l.columns; ++c) {
        int labelMonth = -1;
        for (int r = 0; r < 7; ++r) {
            const QDate day = m_start.addDays(c * 7 + r);
            if (day > m_end)
                continue;
            if (day.day() == 1) {
                labelMonth = day.month();
                break;
            }
        }
        if (c == 0 && labelMonth < 0)
            labelMonth = m_start.month();
        if (labelMonth < 0)
            continue;
        const QString label = L10n::ui(QStringLiteral("%1月")).arg(labelMonth);
        const int w = p.fontMetrics().horizontalAdvance(label);
        const int x = cellRect(c, 0, l).left();
        if (x < lastLabelRight + 8)
            continue;
        p.setPen(Theme::muted());
        p.drawText(QPoint(x, l.top - 6), label);
        lastLabelRight = x + w;
    }

    // 日期方格
    p.setPen(Qt::NoPen);
    int activeDays = 0;
    int longestStreak = 0;
    int currentStreak = 0;
    for (int c = 0; c < l.columns; ++c) {
        for (int r = 0; r < 7; ++r) {
            const QDate day = m_start.addDays(c * 7 + r);
            if (day > m_end)
                continue;
            const qint64 seconds = m_seconds.value(day, 0);
            if (seconds > 0) {
                ++activeDays;
                ++currentStreak;
                longestStreak = qMax(longestStreak, currentStreak);
            } else {
                currentStreak = 0;
            }
            const QRect rect = cellRect(c, r, l);
            const bool hovered = (c == m_hoverColumn && r == m_hoverRow);
            p.setBrush(colorForLevel(levelFor(seconds)));
            p.drawRoundedRect(rect, 2.5, 2.5);
            if (hovered) {
                p.setBrush(Qt::NoBrush);
                QPen pen(Theme::ink(), 1.4);
                p.setPen(pen);
                p.drawRoundedRect(rect.adjusted(-0.5, -0.5, 0.5, 0.5), 3, 3);
                p.setPen(Qt::NoPen);
            }
        }
    }

    // 底部图例 + 汇总
    int legendY = l.top + 7 * l.cell + 6 * l.gap + 13;
    if (legendY + 12 > height())
        legendY = height() - 16;
    p.setFont(scaledFont(this, 10));
    p.setPen(Theme::muted());
    QFontMetrics fm(p.font());
    int x = l.left;
    p.drawText(QRect(x, legendY - 2, 18, 14), Qt::AlignLeft | Qt::AlignVCenter, L10n::ui(QStringLiteral("少")));
    x += 19;
    for (int i = 1; i <= 5; ++i) {
        p.setPen(Qt::NoPen);
        p.setBrush(colorForLevel(i));
        p.drawRoundedRect(QRect(x, legendY + 1, 10, 10), 2.5, 2.5);
        x += 13;
    }
    p.setPen(Theme::muted());
    p.drawText(QRect(x + 3, legendY - 2, 18, 14), Qt::AlignLeft | Qt::AlignVCenter, L10n::ui(QStringLiteral("多")));

    const QString summary = activeDays > 0
            ? L10n::ui(QStringLiteral("已读 %1 天 · 最长连续 %2 天")).arg(activeDays).arg(longestStreak)
            : L10n::ui(QStringLiteral("近 12 个月还没有阅读记录"));
    p.drawText(QRect(l.left, legendY - 2, width() - l.left - 4, 14),
               Qt::AlignRight | Qt::AlignVCenter, summary);
    Q_UNUSED(fm);

    // 最右侧零填充？不绘制未来日期，保持留白
    p.setRenderHint(QPainter::Antialiasing, false);
}

void HeatmapWidget::mouseMoveEvent(QMouseEvent *event)
{
    const CellLayout l = cellLayout();
    int hc = -1;
    int hr = -1;
    if (l.columns > 0) {
        for (int c = 0; c < l.columns && hc < 0; ++c) {
            for (int r = 0; r < 7; ++r) {
                const QDate day = m_start.addDays(c * 7 + r);
                if (day > m_end)
                    continue;
                if (cellRect(c, r, l).adjusted(-1, -1, 1, 1).contains(event->position().toPoint())) {
                    hc = c;
                    hr = r;
                    break;
                }
            }
        }
    }
    if (hc != m_hoverColumn || hr != m_hoverRow) {
        m_hoverColumn = hc;
        m_hoverRow = hr;
        update();
    }
    if (hc >= 0 && hr >= 0) {
        const QDate day = m_start.addDays(hc * 7 + hr);
        const qint64 secs = m_seconds.value(day, 0);
        const QString tip = QStringLiteral("%1 · %2")
                .arg(day.toString(L10n::ui(QStringLiteral("yyyy 年 M 月 d 日"))),
                     secs > 0 ? durationText(secs) : L10n::ui(QStringLiteral("未阅读")));
        const QRect r = cellRect(hc, hr, l);
        Q_UNUSED(r)
        showChartTip(m_tip, event->globalPosition().toPoint(), tip);
    } else {
        hideChartTip(m_tip);
    }
    QWidget::mouseMoveEvent(event);
}

void HeatmapWidget::leaveEvent(QEvent *event)
{
    m_hoverColumn = -1;
    m_hoverRow = -1;
    update();
    hideChartTip(m_tip);
    QWidget::leaveEvent(event);
}

// ======================= HourDistributionWidget =======================

HourDistributionWidget::HourDistributionWidget(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(96);
    setAttribute(Qt::WA_Hover, true);
    m_hours.fill(0, 24);
}

void HourDistributionWidget::setData(const QVector<qint64> &hours)
{
    m_hours = hours;
    if (m_hours.size() != 24)
        m_hours = QVector<qint64>(24, 0);
    m_total = 0;
    m_peak = 0;
    m_peakHour = -1;
    for (int i = 0; i < 24; ++i) {
        const qint64 v = qMax<qint64>(0, m_hours.at(i));
        m_hours[i] = v;
        m_total += v;
        if (v > m_peak) {
            m_peak = v;
            m_peakHour = i;
        }
    }
    m_hoverHour = -1;
    update();
}

QSize HourDistributionWidget::sizeHint() const
{
    return QSize(420, 96);
}

qint64 HourDistributionWidget::totalSeconds() const
{
    return m_total;
}

qint64 HourDistributionWidget::peakHourSeconds() const
{
    return m_peak;
}

int HourDistributionWidget::peakHour() const
{
    return m_peakHour;
}

QRect HourDistributionWidget::barsRect() const
{
    return QRect(0, 4, width(), height() - 22);
}

int HourDistributionWidget::hourAt(const QPoint &pos) const
{
    const QRect area = barsRect();
    if (!area.contains(pos) || width() <= 0)
        return -1;
    const double slot = double(area.width()) / 24.0;
    const int hour = int(pos.x() / qMax(1.0, slot));
    return qBound(0, hour, 23);
}

void HourDistributionWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect area = barsRect();
    const double slot = double(area.width()) / 24.0;
    const int barWidth = qBound(4, int(slot * 0.56), 12);
    const int baseline = area.bottom();

    // 基线
    p.setPen(QPen(Theme::hairlineSoft(), 1));
    p.drawLine(area.left(), baseline + 1, area.right(), baseline + 1);

    p.setPen(Qt::NoPen);
    for (int i = 0; i < 24; ++i) {
        const qint64 secs = i < m_hours.size() ? m_hours.at(i) : 0;
        int h = 2;
        if (m_peak > 0 && secs > 0)
            h = qMax(3, int(qRound(double(secs) / double(m_peak) * (area.height() - 2))));
        const int cx = area.left() + int((i + 0.5) * slot);
        const QRect bar(cx - barWidth / 2, baseline - h + 1, barWidth, h);
        QColor color;
        if (secs <= 0)
            color = Theme::wash();
        else if (i == m_peakHour)
            color = Theme::accent();
        else if (i == m_hoverHour)
            color = Theme::accentDeep();
        else
            color = Theme::mix(Theme::accentSoft(), Theme::accent(), 0.52);
        p.setBrush(color);
        QPainterPath path;
        path.addRoundedRect(bar, 2.5, 2.5);
        p.drawPath(path);
    }

    // 底部小时刻度
    p.setFont(scaledFont(this, 9));
    p.setPen(Theme::muted());
    const QFontMetrics fm(p.font());
    const int ticks[] = { 0, 6, 12, 18, 23 };
    for (int t : ticks) {
        const QString label = QString::number(t);
        const int w = fm.horizontalAdvance(label);
        int cx = area.left() + int((t + 0.5) * slot);
        cx = qBound(w / 2 + 1, cx, width() - w / 2 - 1);
        p.drawText(QRect(cx - w / 2, baseline + 4, w + 2, 14),
                   Qt::AlignCenter, label);
    }
}

void HourDistributionWidget::mouseMoveEvent(QMouseEvent *event)
{
    const int hour = hourAt(event->position().toPoint());
    if (hour != m_hoverHour) {
        m_hoverHour = hour;
        update();
    }
    if (hour >= 0) {
        const qint64 secs = m_hours.value(hour, 0);
        const int pct = m_total > 0 ? int(qRound(secs * 100.0 / double(m_total))) : 0;
        const QString tip = L10n::ui(QStringLiteral("%1:00–%2:00 · %3 · 占 %4%"))
                .arg(hour, 2, 10, QLatin1Char('0'))
                .arg((hour + 1) % 24, 2, 10, QLatin1Char('0'))
                .arg(durationText(secs))
                .arg(pct);
        showChartTip(m_tip, event->globalPosition().toPoint(), tip);
    } else {
        hideChartTip(m_tip);
    }
    QWidget::mouseMoveEvent(event);
}

void HourDistributionWidget::leaveEvent(QEvent *event)
{
    m_hoverHour = -1;
    update();
    hideChartTip(m_tip);
    QWidget::leaveEvent(event);
}
