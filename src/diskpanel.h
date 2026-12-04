#pragma once

#include "diskbench.h"

#include <QGroupBox>

class QComboBox;
class QLabel;
class QPushButton;
class QTimer;

// Drive picker, start button and results for the disk speed test.
class DiskPanel : public QGroupBox {
public:
    explicit DiskPanel(QWidget *parent = nullptr);

private:
    void refreshDrives();
    void toggle();
    void poll();
    void showResults();
    void setStatus(const QString &text) { setTitle("Disk speed — " + text); }

    DiskBench m_bench;
    QComboBox *m_drive, *m_size;
    QPushButton *m_button;
    QLabel *m_values[DiskBench::PhaseCount];
    QTimer *m_poll;
};
