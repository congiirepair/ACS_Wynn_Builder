#include "Lab.h"
#include <QFileDialog>

namespace Wifi {

void Lab::fileActions()
{
    auto fail = [this](const QString &e) { status->setText(e); };
    connect(save, &QPushButton::clicked, this, [this, fail] {
        if (data.rows.isEmpty()) {
            fail(QStringLiteral("No survey data to save · run a scan first"));
            return;
        }
        const auto snapshot = data;
        const QString path = QFileDialog::getSaveFileName(this, "Save survey", QString(), "Survey (*.json)");
        if (path.isEmpty()) return;
        const QString err = saveSurvey(path, snapshot);
        if (!err.isEmpty()) { fail(err); return; }
        status->setText(QStringLiteral("Saved survey · %1 · %2 networks").arg(snapshot.adapter).arg(snapshot.rows.size()));
    });
    connect(load, &QPushButton::clicked, this, [this, fail] {
        const QString path = QFileDialog::getOpenFileName(this, "Open survey", QString(), "Survey (*.json)");
        if (path.isEmpty()) return;
        const Reading reading = openSurvey(path);
        if (!reading.error.isEmpty()) { fail(reading.error); return; }
        timer.stop();
        autoScan->setChecked(false);
        selected.clear();
        focusKey.clear();
        history.clear();
        baseline = Reading();
        demoMode = false;
        setProperty("fromFile", true);
        ingest(reading);
        status->setText(QStringLiteral("Saved survey · %1 · %2 networks").arg(reading.adapter).arg(reading.rows.size()));
    });
    connect(csv, &QPushButton::clicked, this, [this, fail] {
        if (filtered.isEmpty()) {
            fail(QStringLiteral("No filtered networks to export · adjust the filter"));
            return;
        }
        const auto snapshot = filtered;
        const QString path = QFileDialog::getSaveFileName(this, "Export CSV", QString(), "CSV (*.csv)");
        if (path.isEmpty()) return;
        const QString err = exportCsv(path, snapshot);
        if (!err.isEmpty()) { fail(err); return; }
        status->setText(QStringLiteral("Exported CSV · %1 networks").arg(snapshot.size()));
    });
    connect(compare, &QPushButton::clicked, this, [this, fail] {
        if (data.rows.isEmpty()) {
            fail(QStringLiteral("No survey data to compare · run a scan first"));
            return;
        }
        timer.stop();
        autoScan->setChecked(false);
        const QString path = QFileDialog::getOpenFileName(this, "Compare with survey", QString(), "Survey (*.json)");
        if (path.isEmpty()) return;
        const Reading earlier = openSurvey(path);
        if (!earlier.error.isEmpty()) { fail(earlier.error); return; }
        if (earlier.rows.isEmpty()) {
            fail(QStringLiteral("The selected survey has no networks to compare"));
            return;
        }
        baseline = earlier;
        fillDiff();
        tabs->setCurrentWidget(diff);
        status->setText(QStringLiteral("Before: [%1]  →  After: [%2] · all BSSIDs").arg(baseline.adapter, data.adapter));
    });
}

} // namespace Wifi
