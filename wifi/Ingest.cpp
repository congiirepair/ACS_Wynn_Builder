#include "Lab.h"
#include <QSet>
namespace Wifi {
void Lab::ingest(Reading next) {
    const auto linkedRadio = [](const Reading &reading) -> const Radio * {
        for (const Radio &r : reading.rows) {
            if (r.linked)
                return &r;
        }
        return nullptr;
    };
    const Radio *before = linkedRadio(data);
    const Radio *after = linkedRadio(next);
    const bool fromFile = property("fromFile").toBool() || data.cached || next.cached;
    if (!next.error.isEmpty() || demoMode || fromFile || !before || !after) {
        setProperty("lastSwitch", QString());
    } else if (before->bssid != after->bssid) {
        setProperty("lastSwitch", QString("Link change seen %1 · %2 → %3")
            .arg(QTime::currentTime().toString("HH:mm:ss"), before->bssid, after->bssid));
    }
    if (!next.error.isEmpty()) {
        timer.stop();
        autoScan->setChecked(false);
        data = Reading{};
        history.clear();
        selected.clear();
        baseline = Reading();
        filtered.clear();
        status->setText(next.error);
        refresh();
        return;
    }
    for (const Radio &r : next.rows) {
        if (r.dbm < -127 || r.dbm > -1 || r.stamp <= 0)
            continue;
        if (!history.contains(r.bssid) && history.size() >= 1024)
            continue;
        auto &h = history[r.bssid];
        if (!h.isEmpty() && r.stamp <= h.last().first)
            continue;
        h.append({r.stamp, r.dbm});
        if (h.size() > 240)
            h.removeFirst();
    }
    if (!demoMode && !property("fromFile").toBool() && !next.cached && !data.cached &&
        next.adapter == data.adapter && !data.rows.isEmpty()) {
        QSet<QString> previous;
        for (const Radio &r : data.rows)
            previous.insert(r.bssid);
        for (auto &r : next.rows)
            r.fresh = !previous.contains(r.bssid);
    }
    data = std::move(next);
    const QString mode = demoMode ? "SAMPLE DATA" : data.cached ? "Cached · refresh not confirmed" : "Windows WiFi";
    QStringList statusParts{mode, QTime::currentTime().toString("HH:mm:ss"), data.adapter};
    if (data.rows.isEmpty())
        statusParts << "No results";
    const QString lastSwitch = property("lastSwitch").toString();
    if (!lastSwitch.isEmpty())
        statusParts << lastSwitch;
    status->setText(statusParts.join(" · "));
    refresh();
}
}