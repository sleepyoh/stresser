#pragma once

#include <QHash>
#include <QPixmap>
#include <QVector>
#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;

// One log file, column by column. Missing values are NaN.
struct LogData {
    QVector<double> t;  // seconds since the log started
    QHash<QString, QVector<double>> columns;

    static LogData load(const QString &path);
};

// Line chart of some columns of a log. Pointing at it shows the values at that moment.
class LogChart : public QWidget {
public:
    LogChart(const QString &title, const QString &unit, int decimals, bool fromZero);

    void addSeries(const QString &column, const QString &name, const QColor &light, const QColor &dark, double scale = 1);
    void setData(const LogData &data);  // hides the chart if the log has none of its columns
    void setCursorRow(int row);         // -1 = none
    std::function<void(int)> hovered;

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { hovered(-1); }
    void resizeEvent(QResizeEvent *) override { m_cache = {}; }
    void changeEvent(QEvent *e) override;
    QSize minimumSizeHint() const override { return {420, 170}; }

private:
    struct Series { QString column, name; QColor light, dark; double scale; QVector<double> v; double avg, max; };

    QRectF plot() const;
    double xOf(int row) const;
    double yOf(double v) const;
    QColor color(const Series &s) const;
    void drawLines(QPainter &p) const;  // the slow part, kept in m_cache

    QString m_title, m_unit;
    int m_decimals;
    bool m_fromZero;
    QVector<Series> m_series;
    QVector<double> m_t, m_stress;
    double m_lo = 0, m_step = 1, m_hi = 1;
    int m_cursor = -1;
    QPixmap m_cache;
};

// Window with charts of a saved log.
class LogView : public QWidget {
public:
    explicit LogView(QWidget *parent);
    void open(const QString &path);

private:
    void showLog();

    QComboBox *m_file;
    QLabel *m_info;
    QVector<LogChart *> m_charts;
};
