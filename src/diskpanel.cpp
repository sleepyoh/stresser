#include "diskpanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>

namespace {

// Re-reads the drive list each time it opens, so a newly plugged-in drive shows up.
class DriveCombo : public QComboBox {
public:
    std::function<void()> refresh;
    void showPopup() override
    {
        refresh();
        QComboBox::showPopup();
    }
};

}  // namespace

DiskPanel::DiskPanel(QWidget *parent) : QGroupBox("Disk speed", parent)
{
    auto *h = new QHBoxLayout(this);

    auto *combo = new DriveCombo;
    combo->refresh = [this] { refreshDrives(); };
    // Fills the free space whatever the drive names are, so nothing moves when the list changes.
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(24);
    m_drive = combo;
    h->addWidget(m_drive, 1);

    m_size = new QComboBox;
    for (int gb : {1, 5, 10, 20, 50})
        m_size->addItem(QString("%1 GB").arg(gb), gb);
    m_size->setCurrentIndex(1);
    m_size->setToolTip("How much to write and read. 1 GB suits USB sticks; larger sizes also show the speed once a drive's fast cache is full.");

    m_button = new QPushButton("Test speed");
    m_button->setToolTip("Writes at most twice the chosen size to a temporary file, which is removed afterwards.");
    connect(m_button, &QPushButton::clicked, this, &DiskPanel::toggle);
    m_button->setFixedWidth(m_button->sizeHint().width());  // same width when it says "Cancel"
    h->addWidget(m_size);
    h->addWidget(m_button);

    auto addValue = [&](DiskBench::Phase p, const QString &title, const QString &tip) {
        auto *v = new QVBoxLayout;
        auto *t = new QLabel(title);
        t->setAlignment(Qt::AlignCenter);
        auto *l = m_values[p] = new QLabel("—");
        l->setAlignment(Qt::AlignCenter);
        l->setMinimumWidth(125);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setToolTip(tip);
        QFont f = l->font();
        f.setBold(true);
        l->setFont(f);
        v->addWidget(t);
        v->addWidget(l);
        h->addLayout(v);
    };
    addValue(DiskBench::SeqRead, "Read", "Large files: 1 MiB blocks, 8 at a time");
    addValue(DiskBench::SeqWrite, "Write", "Large files: 1 MiB blocks, 8 at a time");
    addValue(DiskBench::RandRead, "Random read", "Small scattered reads: 4 KiB blocks, 32 at a time");
    addValue(DiskBench::RandWrite, "Random write", "Small scattered writes: 4 KiB blocks, 32 at a time");

    m_poll = new QTimer(this);
    m_poll->setInterval(200);
    connect(m_poll, &QTimer::timeout, this, &DiskPanel::poll);

    refreshDrives();
}

void DiskPanel::refreshDrives()
{
    const QString current = m_drive->currentData().toString();
    m_drive->clear();
    for (const auto &t : DiskBench::targets())
        m_drive->addItem(t.label, t.dir);
    m_drive->setCurrentIndex(std::max(0, m_drive->findData(current)));
    m_button->setEnabled(m_drive->count() > 0);
}

void DiskPanel::toggle()
{
    if (m_bench.running()) {
        m_bench.cancel();
        m_button->setEnabled(false);  // until the last I/O is done
        return;
    }
    m_bench.start(m_drive->currentData().toString(), m_size->currentData().toULongLong() * 1000000000ull);
    m_drive->setEnabled(false);
    m_size->setEnabled(false);
    m_button->setText("Cancel");
    m_poll->start();
    showResults();
    setStatus("testing " + m_drive->currentText());
}

void DiskPanel::poll()
{
    const bool running = m_bench.running();
    showResults();
    if (running)
        return;
    m_poll->stop();
    m_drive->setEnabled(true);
    m_size->setEnabled(true);
    m_button->setEnabled(true);
    m_button->setText("Test speed");
    const QString err = m_bench.error();
    setStatus(!err.isEmpty()         ? "failed. " + err
              : m_bench.cancelled() ? QString("cancelled")
                                    : "results for " + m_drive->currentText() + ", " + m_size->currentText());
}

void DiskPanel::showResults()
{
    for (int i = 0; i < DiskBench::PhaseCount; ++i) {
        const double r = m_bench.bytesPerSec(DiskBench::Phase(i));
        QString text = "—";
        if (!std::isnan(r)) {
            const bool random = i == DiskBench::RandRead || i == DiskBench::RandWrite;
            const double iops = r / 4096;
            text = !random       ? QString("%1 MB/s").arg(r / 1e6, 0, 'f', r < 1e8 ? 1 : 0)
                   : iops >= 1e4 ? QString("%1k IOPS").arg(iops / 1e3, 0, 'f', 0)
                                 : QString("%1 IOPS").arg(iops, 0, 'f', 0);
        } else if (m_bench.running() && m_bench.phase() == i) {
            text = QString("testing %1 %").arg(int(m_bench.progress() * 100));
        }
        m_values[i]->setText(text);
    }
}
