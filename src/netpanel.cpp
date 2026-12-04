#include "netpanel.h"
#include "resultcell.h"

#include <QPushButton>

namespace {

QString mbit(double bps)
{
    return std::isnan(bps) ? QString("—") : QString("%1 Mbit/s").arg(bps / 1e6, 0, 'f', bps < 1e8 ? 1 : 0);
}

}  // namespace

NetPanel::NetPanel(QWidget *parent) : QGroupBox("Network", parent)
{
    auto *v = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    v->addLayout(top);
    m_traffic = new QLabel;
    m_traffic->setToolTip("Traffic right now, on all network cards together");
    top->addWidget(m_traffic, 1);
    m_button = new QPushButton("Test speed");
    m_button->setFixedWidth(m_button->sizeHint().width());
    m_button->setToolTip("Measures your internet connection against speed.cloudflare.com, which will see your IP address.\n"
                         "Takes about 15 seconds. Uses a lot of data: about 1.5 GB on a 1 Gbit/s line.");
    connect(m_button, &QPushButton::clicked, this, &NetPanel::toggle);
    top->addWidget(m_button);

    auto *row = new QHBoxLayout;
    v->addLayout(row);
    m_values[NetTest::Download] = addResultCell(row, "Download", "6 connections at once");
    m_values[NetTest::Upload] = addResultCell(row, "Upload", "6 connections at once");
    m_values[NetTest::Ping] = addResultCell(row, "Ping", "Round trip to the nearest Cloudflare server");

    m_poll.setInterval(200);
    connect(&m_poll, &QTimer::timeout, this, &NetPanel::showResults);
    connect(&m_test, &NetTest::finished, this, [this] {
        m_poll.stop();
        m_button->setText("Test speed");
        showResults();
        setTitle(!m_test.error().isEmpty() ? "Network — failed. " + m_test.error()
                 : m_test.cancelled()      ? QString("Network — cancelled")
                                           : QString("Network — internet speed"));
    });
    setTraffic(NAN, NAN);
}

void NetPanel::setTraffic(double downBps, double upBps)
{
    m_traffic->setText("Now:  ↓ " + mbit(downBps) + "   ↑ " + mbit(upBps));
}

void NetPanel::toggle()
{
    if (m_test.running()) {
        m_test.cancel();
        return;
    }
    m_button->setText("Cancel");
    setTitle("Network — testing internet speed");
    m_test.start();
    m_poll.start();
    showResults();
}

void NetPanel::showResults()
{
    for (int i = 0; i < NetTest::PhaseCount; ++i) {
        const double r = m_test.result(NetTest::Phase(i));
        m_values[i]->setText(!std::isnan(r) ? (i == NetTest::Ping ? QString("%1 ms").arg(r, 0, 'f', 1) : mbit(r))
                             : m_test.running() && m_test.phase() == i ? QString("testing %1 %").arg(int(m_test.progress() * 100))
                                                                       : QString("—"));
    }
}
