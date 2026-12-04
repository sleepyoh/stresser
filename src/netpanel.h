#pragma once

#include "nettest.h"

#include <QGroupBox>

class QLabel;
class QPushButton;

// Current network traffic, and a button for the internet speed test.
class NetPanel : public QGroupBox {
public:
    explicit NetPanel(QWidget *parent = nullptr);

    void setTraffic(double downBps, double upBps);  // bit/s

private:
    void toggle();
    void showResults();

    NetTest m_test;
    QLabel *m_traffic;
    QPushButton *m_button;
    QLabel *m_values[NetTest::PhaseCount];
    QTimer m_poll;
};
