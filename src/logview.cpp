#include "logview.h"
#include "runlog.h"

#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace {

QString hms(double secs)
{
    const int s = int(secs);
    const QString ms = QString("%1:%2").arg(s / 60 % 60, s >= 3600 ? 2 : 1, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
    return s >= 3600 ? QString("%1:").arg(s / 3600) + ms : ms;
}

// A round step (1, 2 or 5 times a power of ten) that splits the range into about four parts.
double niceStep(double range)
{
    const double raw = std::max(range, 1e-6) / 4, mag = std::pow(10, std::floor(std::log10(raw)));
    for (double f : {1.0, 2.0, 5.0})
        if (f * mag >= raw * 0.999)
            return f * mag;
    return 10 * mag;
}

double timeStep(double range)
{
    for (double s : {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 14400, 28800})
        if (range / s <= 8)
            return s;
    return 86400;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// LogData

LogData LogData::load(const QString &path)
{
    LogData d;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return d;
    const QList<QByteArray> head = f.readLine().trimmed().split(',');
    const int timeCol = head.indexOf("elapsed_s");
    QVector<QVector<double>> cols(head.size());
    while (!f.atEnd()) {
        const QList<QByteArray> cells = f.readLine().trimmed().split(',');
        if (cells.size() != head.size() || timeCol < 0)
            continue;  // e.g. a half-written last line after a crash
        for (int i = 0; i < cells.size(); ++i) {
            bool ok = false;
            const double v = cells[i].toDouble(&ok);
            cols[i] << (ok ? v : NAN);
        }
    }
    for (int i = 0; i < head.size(); ++i)
        d.columns[QString::fromUtf8(head[i])] = cols[i];
    d.t = d.columns.value("elapsed_s");
    return d;
}

// ---------------------------------------------------------------------------------------------
// LogChart

LogChart::LogChart(const QString &title, const QString &unit, int decimals, bool fromZero)
    : m_title(title), m_unit(unit), m_decimals(decimals), m_fromZero(fromZero)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void LogChart::addSeries(const QString &column, const QString &name, const QColor &light, const QColor &dark, double scale)
{
    m_series.append({column, name, light, dark, scale, {}, NAN, NAN});
}

void LogChart::setData(const LogData &data)
{
    m_t = data.t;
    m_stress = data.columns.value("stress_test");
    m_cursor = -1;
    m_cache = {};
    double lo = INFINITY, hi = -INFINITY;
    for (Series &s : m_series) {
        s.v = data.columns.value(s.column);
        double sum = 0;
        int n = 0;
        s.avg = s.max = NAN;
        for (double &v : s.v) {
            v *= s.scale;
            if (std::isnan(v))
                continue;
            sum += v;
            ++n;
            lo = std::min(lo, v);
            hi = std::max(hi, v);
            s.max = std::isnan(s.max) ? v : std::max(s.max, v);
        }
        if (n)
            s.avg = sum / n;
    }
    setVisible(hi >= lo);
    if (hi < lo)
        return;
    if (m_fromZero)
        lo = 0;
    if (m_unit == "%")
        hi = 100;
    m_step = niceStep(std::max(hi - lo, std::pow(10, -m_decimals)));
    m_lo = std::floor(lo / m_step) * m_step;
    m_hi = std::max(std::ceil(hi / m_step - 1e-9) * m_step, m_lo + m_step);
    update();
}

void LogChart::setCursorRow(int row)
{
    if (row != m_cursor) {
        m_cursor = row;
        update();
    }
}

void LogChart::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::PaletteChange)
        m_cache = {};
    QWidget::changeEvent(e);
}

void LogChart::mouseMoveEvent(QMouseEvent *e)
{
    if (m_t.isEmpty())
        return;
    const QRectF r = plot();
    const double t = m_t.first() + (e->position().x() - r.left()) / r.width() * (m_t.last() - m_t.first());
    int i = int(std::lower_bound(m_t.begin(), m_t.end(), t) - m_t.begin());
    i = std::min(i, int(m_t.size()) - 1);
    if (i > 0 && t - m_t[i - 1] < m_t[i] - t)
        --i;
    hovered(i);
}

QRectF LogChart::plot() const { return QRectF(46, 58, width() - 46 - 16, height() - 58 - 28); }

double LogChart::xOf(int row) const
{
    const QRectF r = plot();
    return r.left() + r.width() * (m_t[row] - m_t.first()) / std::max(1.0, m_t.last() - m_t.first());
}

double LogChart::yOf(double v) const
{
    const QRectF r = plot();
    return r.bottom() - r.height() * (v - m_lo) / (m_hi - m_lo);
}

QColor LogChart::color(const Series &s) const { return palette().color(QPalette::Base).lightness() < 128 ? s.dark : s.light; }

void LogChart::drawLines(QPainter &p) const
{
    const QPalette pal = palette();
    const QRectF r = plot();
    p.fillRect(rect(), pal.color(QPalette::Base));
    p.setFont(font());
    QColor grid = pal.color(QPalette::Text), shade = grid;
    grid.setAlpha(35);
    shade.setAlpha(18);

    // Shade the stress tests, unless the whole log is one.
    if (m_stress.contains(0.0)) {
        for (int i = 0; i < m_stress.size(); ++i) {
            if (m_stress[i] != 1)
                continue;
            int end = i;
            while (end + 1 < m_stress.size() && m_stress[end + 1] == 1)
                ++end;
            p.fillRect(QRectF(QPointF(xOf(i), r.top()), QPointF(xOf(end), r.bottom())), shade);
            i = end;
        }
    }

    const int axisDecimals = std::max(0, int(std::ceil(-std::log10(m_step) - 1e-9)));
    for (double v = m_lo; v <= m_hi + m_step / 2; v += m_step) {
        p.setPen(grid);
        p.drawLine(QPointF(r.left(), yOf(v)), QPointF(r.right(), yOf(v)));
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QRectF(0, yOf(v) - 10, r.left() - 6, 20), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'f', axisDecimals));
    }
    const double range = m_t.last() - m_t.first(), step = timeStep(range);
    for (double t = 0; t <= range; t += step) {
        const double x = r.left() + r.width() * t / std::max(1.0, range);
        p.drawText(QRectF(x - 40, r.bottom() + 7, 80, 20), Qt::AlignHCenter | Qt::AlignTop, hms(t));
    }

    p.setRenderHint(QPainter::Antialiasing);
    for (const Series &s : m_series) {
        QPainterPath path;
        bool pen = false;
        for (int i = 0; i < s.v.size(); ++i) {
            if (std::isnan(s.v[i])) { pen = false; continue; }
            if (i > 0 && m_t[i] - m_t[i - 1] > 10)
                pen = false;  // the PC was asleep: leave a gap
            const QPointF pt(xOf(i), yOf(s.v[i]));
            if (pen) path.lineTo(pt); else path.moveTo(pt);
            pen = true;
        }
        p.setPen(QPen(color(s), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    }
}

void LogChart::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (m_t.isEmpty())
        return;
    if (m_cache.isNull()) {
        m_cache = QPixmap(size() * devicePixelRatioF());
        m_cache.setDevicePixelRatio(devicePixelRatioF());
        QPainter cp(&m_cache);
        drawLines(cp);
    }
    p.drawPixmap(0, 0, m_cache);
    p.setRenderHint(QPainter::Antialiasing);

    const QPalette pal = palette();
    const QRectF r = plot();
    const bool cursor = m_cursor >= 0 && m_cursor < m_t.size();
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    p.setPen(pal.color(QPalette::Text));
    p.drawText(QRectF(10, 4, width() - 20, 20), Qt::AlignLeft | Qt::AlignVCenter, m_title + " (" + m_unit + ")");
    if (cursor)
        p.drawText(QRectF(10, 4, width() - 20, 20), Qt::AlignRight | Qt::AlignVCenter, "at " + hms(m_t[m_cursor]));

    // Legend: average and max, or the values under the pointer. Fixed slots, so nothing jumps around.
    p.setFont(font());
    const double slot = (width() - 20) / double(std::max<qsizetype>(3, m_series.size()));
    for (int i = 0; i < m_series.size(); ++i) {
        const Series &s = m_series[i];
        const double x = 10 + i * slot;
        p.setPen(QPen(color(s), 3));
        p.drawLine(QPointF(x, 36), QPointF(x + 12, 36));
        auto num = [&](double v) { return std::isnan(v) ? QString("—") : QString::number(v, 'f', m_decimals); };
        const QString text = s.name + (cursor ? "  " + num(s.v.value(m_cursor, NAN)) : "  avg " + num(s.avg) + ", max " + num(s.max));
        p.setPen(pal.color(QPalette::Text));
        p.drawText(QRectF(x + 18, 26, slot - 22, 20), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(text, Qt::ElideRight, int(slot - 22)));
    }

    if (cursor) {
        const double x = xOf(m_cursor);
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        for (const Series &s : m_series) {
            const double v = s.v.value(m_cursor, NAN);
            if (std::isnan(v))
                continue;
            p.setPen(QPen(pal.color(QPalette::Base), 2));
            p.setBrush(color(s));
            p.drawEllipse(QPointF(x, yOf(v)), 5, 5);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// LogView

LogView::LogView(QWidget *parent) : QWidget(parent, Qt::Window)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("Stresser — Log");
    resize(1280, 800);

    auto *root = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    root->addLayout(top);
    top->addWidget(new QLabel("Log:"));
    m_file = new QComboBox;
    m_file->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    top->addWidget(m_file);
    m_info = new QLabel;
    top->addWidget(m_info, 1);
    auto *raw = new QPushButton("Open as table");
    raw->setToolTip("Opens the CSV file, e.g. in a spreadsheet");
    connect(raw, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(m_file->currentData().toString())); });
    top->addWidget(raw);

    // Each part keeps its colour in every chart.
    const QColor cpu[] = {"#257de0", "#338ced"}, gpu[] = {"#f47230", "#e76624"}, vram[] = {"#00b894", "#00a888"},
                 ram[] = {"#6a4ce2", "#9887ef"}, down[] = {"#008a17", "#0aac23"}, up[] = {"#ee7fac", "#e24d8b"};
    auto *temp = new LogChart("Temperature", "°C", 0, false);
    temp->addSeries("cpu_temp_c", "CPU", cpu[0], cpu[1]);
    temp->addSeries("gpu_hotspot_c", "GPU", gpu[0], gpu[1]);
    temp->addSeries("gpu_mem_c", "GPU memory", vram[0], vram[1]);
    auto *power = new LogChart("Power", "W", 0, true);
    power->addSeries("cpu_power_w", "CPU", cpu[0], cpu[1]);
    power->addSeries("gpu_power_w", "GPU", gpu[0], gpu[1]);
    auto *load = new LogChart("Load", "%", 0, true);
    load->addSeries("cpu_usage_pct", "CPU", cpu[0], cpu[1]);
    load->addSeries("gpu_busy_pct", "GPU", gpu[0], gpu[1]);
    auto *clock = new LogChart("Clock speed", "GHz", 2, true);
    clock->addSeries("cpu_clock_avg_mhz", "CPU", cpu[0], cpu[1], 0.001);
    clock->addSeries("gpu_clock_mhz", "GPU", gpu[0], gpu[1], 0.001);
    auto *memory = new LogChart("Memory used", "GiB", 1, true);
    memory->addSeries("ram_used_mib", "RAM", ram[0], ram[1], 1 / 1024.0);
    memory->addSeries("vram_used_mib", "GPU memory", vram[0], vram[1], 1 / 1024.0);
    auto *net = new LogChart("Network", "Mbit/s", 1, true);
    net->addSeries("net_down_mbit", "Download", down[0], down[1]);
    net->addSeries("net_up_mbit", "Upload", up[0], up[1]);
    m_charts = {temp, power, load, clock, memory, net};

    auto *grid = new QGridLayout;
    root->addLayout(grid, 1);
    for (int i = 0; i < m_charts.size(); ++i) {
        grid->addWidget(m_charts[i], i / 2, i % 2);
        m_charts[i]->hovered = [this](int row) {
            for (LogChart *c : m_charts)
                c->setCursorRow(row);
        };
    }
    connect(m_file, &QComboBox::currentIndexChanged, this, &LogView::showLog);
}

void LogView::open(const QString &path)
{
    {
        const QSignalBlocker block(m_file);
        m_file->clear();
        for (const QString &f : RunLog::saved()) {
            const QDateTime when = QDateTime::fromString(QFileInfo(f).completeBaseName(), "yyyy-MM-dd_HH-mm-ss");
            m_file->addItem(when.isValid() ? when.toString("yyyy-MM-dd  HH:mm:ss") : QFileInfo(f).fileName(), f);
        }
        m_file->setCurrentIndex(std::max(0, m_file->findData(path)));
    }
    showLog();
}

void LogView::showLog()
{
    const LogData d = LogData::load(m_file->currentData().toString());
    for (LogChart *c : m_charts)
        c->setData(d);
    const QVector<double> stress = d.columns.value("stress_test");
    m_info->setText(d.t.isEmpty() ? QString("This log is empty")
                                  : "Length " + hms(d.t.last() - d.t.first()) +
                                        (stress.contains(1.0) && stress.contains(0.0) ? "  ·  shaded = stress test running" : ""));
}
