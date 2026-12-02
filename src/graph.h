#pragma once

#include <QColor>
#include <QVector>
#include <QWidget>

// Scrolling line chart: one sample per tick, several series sharing one Y axis.
class Graph : public QWidget {
public:
    Graph(const QString &title, const QString &unit, double yMax, QWidget *parent = nullptr);

    void addSeries(const QString &name, const QColor &color);
    void addSample(const QVector<double> &values);  // one value per series, NaN = gap
    void setYMax(double y) { m_yMax = y; update(); }
    void setCapacity(int n) { m_capacity = n; }

protected:
    void paintEvent(QPaintEvent *) override;
    QSize sizeHint() const override { return {360, 140}; }
    QSize minimumSizeHint() const override { return {200, 100}; }

private:
    struct Series { QString name; QColor color; QVector<double> data; };
    QString m_title, m_unit;
    double m_yMax;
    int m_capacity = 300;
    QVector<Series> m_series;
};

// Small vertical bar per logical CPU.
class CoreBars : public QWidget {
public:
    using QWidget::QWidget;
    void setValues(const QVector<double> &v) { m_values = v; update(); }

protected:
    void paintEvent(QPaintEvent *) override;
    QSize sizeHint() const override { return {360, 46}; }

private:
    QVector<double> m_values;
};
