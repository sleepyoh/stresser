#include "graph.h"

#include <QPainter>
#include <QPainterPath>
#include <cmath>

Graph::Graph(const QString &title, const QString &unit, double yMax, QWidget *parent)
    : QWidget(parent), m_title(title), m_unit(unit), m_yMax(yMax)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void Graph::addSeries(const QString &name, const QColor &color) { m_series.append({name, color, {}}); }

void Graph::addSample(const QVector<double> &values)
{
    for (int i = 0; i < m_series.size(); ++i) {
        auto &d = m_series[i].data;
        d.append(values.value(i, NAN));
        if (d.size() > m_capacity)
            d.remove(0, d.size() - m_capacity);
    }
    update();
}

void Graph::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const QRectF outer = rect().adjusted(0, 0, -1, -1);
    p.fillRect(outer, pal.color(QPalette::Base));
    p.setPen(pal.color(QPalette::Mid));
    p.drawRect(outer);

    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    p.setFont(small);
    const QFontMetricsF fm(small);
    const qreal lineH = 16, pad = 6, gap = 12;

    // Header: title on the left, legend (latest values) on the right. If the
    // two don't fit side by side, the legend moves to its own row below.
    const QString header = m_title + (m_unit.isEmpty() ? "" : " (" + m_unit + ")");
    QStringList legend;
    qreal legendW = 0;
    for (const auto &s : m_series) {
        double last = s.data.isEmpty() ? NAN : s.data.last();
        legend << s.name + " " + (std::isnan(last) ? QString("—") : QString::number(last, 'f', 0));
        // Measure against a 3-digit value so the layout doesn't flip as numbers change.
        const qreal w = std::max(fm.horizontalAdvance(legend.last()), fm.horizontalAdvance(s.name + " 000"));
        legendW += w + (legendW > 0 ? gap : 0);
    }
    const qreal avail = width() - 2 * pad;
    const bool wrap = legendW > 0 && fm.horizontalAdvance(header) + gap + legendW > avail;
    const qreal legendY = wrap ? 2 + lineH : 2;

    const int left = 34, right = 6, bottom = 6;
    const int top = int(legendY + lineH) + 8;  // room for the top Y label
    const QRectF plot(left, top, width() - left - right, height() - top - bottom);

    // Y scale grows when a value goes above yMax.
    double maxV = 0;
    for (const auto &s : m_series)
        for (double v : s.data)
            if (!std::isnan(v))
                maxV = std::max(maxV, v);
    const double yMax = maxV > m_yMax ? maxV * 1.05 : m_yMax;

    QColor grid = pal.color(QPalette::Text);
    grid.setAlpha(40);
    for (int i = 0; i <= 4; ++i) {
        double y = plot.bottom() - plot.height() * i / 4.0;
        p.setPen(grid);
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QRectF(0, y - 8, left - 4, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(yMax * i / 4.0, 'f', 0));
    }

    p.setPen(pal.color(QPalette::Text));
    p.drawText(QRectF(pad, 2, avail, lineH), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(header, Qt::ElideRight, avail));
    qreal x = width() - pad;
    for (int i = m_series.size() - 1; i >= 0; --i) {
        const qreal w = fm.horizontalAdvance(legend[i]);
        x -= w;
        p.setPen(m_series[i].color);
        p.drawText(QRectF(x, legendY, w, lineH), Qt::AlignLeft | Qt::AlignVCenter, legend[i]);
        x -= gap;
    }

    // Lines, newest sample at the right edge.
    p.setClipRect(plot);
    const double dx = plot.width() / std::max(1, m_capacity - 1);
    for (const auto &s : m_series) {
        QPainterPath path;
        bool pen = false;
        const int n = s.data.size();
        for (int i = 0; i < n; ++i) {
            double v = s.data[i];
            if (std::isnan(v)) { pen = false; continue; }
            QPointF pt(plot.right() - (n - 1 - i) * dx, plot.bottom() - plot.height() * v / yMax);
            if (pen) path.lineTo(pt); else path.moveTo(pt);
            pen = true;
        }
        p.setPen(QPen(s.color, 1.8));
        p.drawPath(path);
    }
}

void CoreBars::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const int n = m_values.size();
    if (!n)
        return;
    const QPalette pal = palette();
    const qreal gap = 2, w = (width() - gap * (n - 1)) / n;
    for (int i = 0; i < n; ++i) {
        QRectF slot(i * (w + gap), 0, w, height());
        p.fillRect(slot, pal.color(QPalette::Base));
        double v = std::clamp(m_values[i], 0.0, 100.0);
        QRectF bar(slot.left(), slot.bottom() - slot.height() * v / 100.0, w, slot.height() * v / 100.0);
        QColor c = QColor::fromHsvF(std::max(0.0, 0.33 - 0.33 * v / 100.0), 0.75, 0.9);
        p.fillRect(bar, c);
    }
}
