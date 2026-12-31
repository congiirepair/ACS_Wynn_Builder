#include "Lab.h"
namespace Wifi {
void Lab::wire()
{
    connect(query, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(band, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { refresh(); });
    connect(security, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { refresh(); });
    connect(net, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) { if (row >= 0) focusRadio(); });
    connect(sample, &QPushButton::clicked, this, [this] {
        autoScan->setChecked(false); timer.stop();
        history.clear(); selected.clear(); focusKey.clear(); baseline = Reading{};
        setProperty("fromFile", false);
        demoMode = true;
        frame = 16;
        auto now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 1; i < 16; ++i) {
            const Reading snap = demo(i);
            for (const Radio &r : snap.rows)
                history[r.bssid].append({now - (16 - i) * 15000, r.dbm});
        }
        ingest(demo(frame));
    });
    connect(autoScan, &QCheckBox::toggled, this, [this](bool on) {
        autoScan->setText(on ? "Live on" : "Live off");
        if (!on) { timer.stop(); return; }
        if (!demoMode && !watcher.isRunning()) startScan();
        if (autoScan->isChecked()) timer.start(demoMode ? 1500 : 15000);
    });
    connect(&timer, &QTimer::timeout, this, [this] {
        if (watcher.isRunning()) return;
        if (demoMode) ingest(demo(++frame)); else startScan();
    });
    connect(adapter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        timer.stop(); autoScan->setChecked(false); demoMode = false;
        history.clear(); selected.clear(); focusKey.clear(); baseline = Reading{};
        setProperty("fromFile", false);
        data = Reading{}; filtered.clear(); refresh();
        status->setText("Ready · Scan now");
    });
    connect(&watcher, &QFutureWatcher<Reading>::finished, this, [this] {
        scan->setEnabled(true); adapter->setEnabled(true); load->setEnabled(true);
        sample->setEnabled(true); compare->setEnabled(true);
        const Reading result = watcher.result();
        if (!result.adapter.isEmpty() && result.adapter != adapter->currentText()) {
            Reading error;
            error.error = "Adapter changed. Reopen WiFi diagnostics to reload adapters.";
            ingest(error);
        } else {
            ingest(result);
        }
    });
}
void Lab::startScan()
{
    if (watcher.isRunning()) return;
    if (property("fromFile").toBool()) {
        history.clear(); selected.clear(); focusKey.clear(); baseline = Reading{};
        data = Reading{}; filtered.clear(); refresh();
        setProperty("fromFile", false);
    }
    if (demoMode) {
        autoScan->setChecked(false); timer.stop();
        demoMode = false; history.clear(); selected.clear(); focusKey.clear();
        baseline = Reading{}; data = Reading{}; filtered.clear(); refresh();
    }
    const int index = adapter->currentIndex();
    if (index < 0 || adapter->currentText().isEmpty() ||
        adapter->currentText() == "No WiFi adapter") {
        autoScan->setChecked(false); timer.stop();
        status->setText("No WiFi adapter. Check WiFi and the WLAN AutoConfig service, then reopen diagnostics."); return;
    }
    scan->setEnabled(false); adapter->setEnabled(false); load->setEnabled(false);
    sample->setEnabled(false); compare->setEnabled(false);
    status->setText("Scanning...");
    watcher.setFuture(QtConcurrent::run([index] { return survey(index); }));
}
}
