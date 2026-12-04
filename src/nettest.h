#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVector>

#include <array>
#include <cmath>

class QNetworkReply;
class QTcpSocket;

// Internet speed test against speed.cloudflare.com. Only contacts it while a test runs.
class NetTest : public QObject {
    Q_OBJECT
public:
    enum Phase { Ping, Download, Upload, PhaseCount };

    explicit NetTest(QObject *parent = nullptr);
    ~NetTest() override { cleanup(); }

    void start();
    void cancel();

    bool running() const { return m_running; }
    bool cancelled() const { return m_cancelled; }
    Phase phase() const { return m_phase; }
    double progress() const;                                // 0..1 within the current phase
    double result(Phase p) const { return m_results[p]; }  // ms, bit/s, bit/s; NaN until done
    QString error() const { return m_error; }

signals:
    void finished();

private:
    void tick();
    void ping();
    void startTransfer(Phase p);
    void addRequest();
    void finish(const QString &error = {});
    void cleanup();

    QNetworkAccessManager m_net;
    QTimer m_timer;
    QElapsedTimer m_clock;
    Phase m_phase = Ping;
    bool m_running = false, m_cancelled = false;
    QString m_error;
    std::array<double, PhaseCount> m_results{NAN, NAN, NAN};

    QTcpSocket *m_socket = nullptr;
    QHostAddress m_address;
    QVector<double> m_pings;

    QVector<QNetworkReply *> m_replies;
    QByteArray m_payload;
    qint64 m_bytes = 0, m_baseBytes = 0, m_baseMs = 0;
};
