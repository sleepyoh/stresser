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

    const int top = 20, left = 34, right = 6, bottom = 6;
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
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    p.setFont(small);
    for (int i = 0; i <= 4; ++i) {
        double y = plot.bottom() - plot.height() * i / 4.0;
        p.setPen(grid);
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QRectF(0, y - 8, left - 4, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(yMax * i / 4.0, 'f', 0));
    }

    // Title + legend with latest values.
    QString header = m_title + (m_unit.isEmpty() ? "" : " (" + m_unit + ")");
    p.setPen(pal.color(QPalette::Text));
    p.drawText(QRectF(6, 2, width() - 12, 16), Qt::AlignLeft | Qt::AlignVCenter, header);
    qreal x = width() - 6;
    for (int i = m_series.size() - 1; i >= 0; --i) {
        const auto &s = m_series[i];
        double last = s.data.isEmpty() ? NAN : s.data.last();
        QString txt = s.name + " " + (std::isnan(last) ? QString("—") : QString::number(last, 'f', 0));
        qreal w = p.fontMetrics().horizontalAdvance(txt);
        x -= w;
        p.setPen(s.color);
        p.drawText(QPointF(x, 14), txt);
        x -= 12;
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
