#include "nettest.h"

#include <QNetworkReply>
#include <QRandomGenerator>
#include <QTcpSocket>

#include <algorithm>
#include <memory>

namespace {

const QString kHost = "speed.cloudflare.com";
constexpr int kPings = 10;
constexpr int kStreams = 6;                // parallel connections, the most Qt opens to one host
constexpr int kRequestBytes = 25'000'000;  // the server refuses requests of 100 MB
constexpr qint64 kWarmupMs = 1000;         // not counted: connections are still speeding up
constexpr qint64 kTransferMs = 6000;

}  // namespace

NetTest::NetTest(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(100);
    connect(&m_timer, &QTimer::timeout, this, &NetTest::tick);
}

void NetTest::start()
{
    cleanup();
    m_running = true;
    m_cancelled = false;
    m_error.clear();
    m_results.fill(NAN);
    m_pings.clear();
    m_address.clear();
    m_phase = Ping;
    m_clock.start();
    m_timer.start();
    ping();
}

void NetTest::cancel()
{
    m_cancelled = true;
    finish();
}

double NetTest::progress() const
{
    return m_phase == Ping ? double(m_pings.size()) / kPings : std::min(1.0, double(m_clock.elapsed()) / kTransferMs);
}

void NetTest::tick()
{
    const qint64 ms = m_clock.elapsed();
    if (m_phase == Ping) {
        if (ms > 5000)
            finish("No answer from " + kHost);
        return;
    }
    if (!m_baseMs && ms >= kWarmupMs) {
        m_baseMs = ms;
        m_baseBytes = m_bytes;
    }
    if (ms < kTransferMs)
        return;
    if (m_bytes == m_baseBytes) {
        finish("No data came through");
        return;
    }
    m_results[m_phase] = double(m_bytes - m_baseBytes) * 8000.0 / double(ms - m_baseMs);
    cleanup();
    if (m_phase == Download)
        startTransfer(Upload);
    else
        finish();
}

// Ping = the time to open a TCP connection, which is one round trip to the server.
void NetTest::ping()
{
    m_socket = new QTcpSocket(this);
    auto clock = std::make_shared<QElapsedTimer>();
    connect(m_socket, &QTcpSocket::connected, this, [this, clock] {
        const double ms = double(clock->nsecsElapsed()) / 1e6;
        if (m_address.isNull())
            m_address = m_socket->peerAddress();  // the first one includes the name lookup, so it isn't counted
        else
            m_pings << ms;
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
        if (m_pings.size() < kPings) {
            ping();
            return;
        }
        std::sort(m_pings.begin(), m_pings.end());
        m_results[Ping] = m_pings[kPings / 2];
        startTransfer(Download);
    });
    connect(m_socket, &QTcpSocket::errorOccurred, this, [this] { finish(m_socket->errorString()); });
    clock->start();
    if (m_address.isNull())
        m_socket->connectToHost(kHost, 443);
    else
        m_socket->connectToHost(m_address, 443);
}

void NetTest::startTransfer(Phase p)
{
    m_phase = p;
    m_bytes = m_baseBytes = m_baseMs = 0;
    if (p == Upload && m_payload.isEmpty()) {
        m_payload.resize(kRequestBytes);
        QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(m_payload.data()), m_payload.size() / 4);
    }
    m_clock.start();
    for (int i = 0; i < kStreams; ++i)
        addRequest();
}

void NetTest::addRequest()
{
    const bool down = m_phase == Download;
    QNetworkRequest req(QUrl("https://" + kHost + (down ? QString("/__down?bytes=%1").arg(kRequestBytes) : QString("/__up"))));
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);  // HTTP/2 would share one connection
    req.setRawHeader("Accept-Encoding", "identity");
    if (!down)
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");

    QNetworkReply *r = down ? m_net.get(req) : m_net.post(req, m_payload);
    m_replies << r;
    if (down) {
        connect(r, &QNetworkReply::readyRead, this, [this, r] { m_bytes += r->readAll().size(); });
    } else {
        connect(r, &QNetworkReply::uploadProgress, this, [this, last = qint64(0)](qint64 sent, qint64) mutable {
            if (sent > last) {
                m_bytes += sent - last;
                last = sent;
            }
        });
    }
    connect(r, &QNetworkReply::finished, this, [this, r] {
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString err = r->error() == QNetworkReply::NoError ? QString()
                            : status == 429                      ? QString("Too many tests in a row, try again later")
                                                                 : r->errorString();
        if (!err.isEmpty()) {
            finish(err);
            return;
        }
        m_replies.removeOne(r);
        r->deleteLater();
        addRequest();
    });
}

void NetTest::finish(const QString &error)
{
    if (!m_running)
        return;
    m_running = false;
    m_error = error;
    m_timer.stop();
    cleanup();
    emit finished();
}

void NetTest::cleanup()
{
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    for (QNetworkReply *r : std::exchange(m_replies, {})) {
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
}
