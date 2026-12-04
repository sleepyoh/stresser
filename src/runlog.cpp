#include "runlog.h"

#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QThreadPool>

#include <cmath>
#include <unistd.h>

static QString logDir() { return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Stresser"; }

QStringList RunLog::saved()
{
    QStringList out;
    for (const QFileInfo &f : QDir(logDir()).entryInfoList({"*.csv"}, QDir::Files, QDir::Name | QDir::Reversed))
        out << f.filePath();
    return out;
}

bool RunLog::start()
{
    stop();
    m_header = false;
    const QString dir = logDir();
    m_file.setFileName(dir + "/" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + ".csv");
    return QDir().mkpath(dir) && m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
}

void RunLog::addRow(qint64 elapsedSecs, const QVector<QPair<const char *, double>> &values)
{
    if (!active())
        return;
    QByteArray out;
    if (!m_header) {
        out = "time,elapsed_s";
        for (const auto &v : values)
            out += QByteArray(",") + v.first;
        out += '\n';
        m_header = true;
    }
    out += QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss").toUtf8() + ',' + QByteArray::number(elapsedSecs);
    for (const auto &v : values) {
        out += ',';
        if (!std::isnan(v.second))
            out += QByteArray::number(std::round(v.second * 10) / 10, 'g', 12);
    }
    out += '\n';
    m_file.write(out);
    m_file.flush();

    // Syncing can take a while on a busy disk, so keep it off the GUI thread.
    const int fd = dup(m_file.handle());
    if (fd >= 0)
        QThreadPool::globalInstance()->start([fd] { fdatasync(fd); close(fd); });
}
