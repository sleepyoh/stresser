#pragma once

#include <QFile>
#include <QPair>
#include <QVector>

// CSV log of the sensors. Every row is pushed to disk right away, so the log survives a freeze.
class RunLog {
public:
    bool start();  // creates Documents/Stresser/<date>.csv
    void stop() { m_file.close(); }
    bool active() const { return m_file.isOpen(); }
    QString path() const { return m_file.fileName(); }
    static QStringList saved();  // all saved logs, newest first

    void addRow(qint64 elapsedSecs, const QVector<QPair<const char *, double>> &values);  // NaN = empty cell

private:
    QFile m_file;
    bool m_header = false;
};
