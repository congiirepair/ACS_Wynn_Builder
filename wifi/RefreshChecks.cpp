#include "Graph.h"
namespace Wifi {
bool graphRefreshCheck(Lab &w) {
    const Reading r = demo(16);
    if (r.rows.size() < 3) return false;
    w.focusKey = r.rows.at(0).bssid;
    w.ingest(r);
    QList<Radio> top = leaders(&w);
    if (top.size() != 3) return false;
    for (int i = 0; i < 3; ++i) if (top.at(i).bssid != r.rows.at(i).bssid) return false;
    int before = 0;
    for (const auto &v : w.history) before += int(v.size());
    w.ingest(r);
    int after = 0;
    for (const auto &v : w.history) after += int(v.size());
    if (after != before) return false;
    Reading cut = r;
    cut.rows.removeFirst();
    w.ingest(cut);
    if (!w.selected.isEmpty() || w.focusKey != r.rows.at(0).bssid || !leaders(&w).isEmpty()) return false;
    w.ingest(r);
    if (w.selected != r.rows.at(0).bssid) return false;
    Reading stronger = r;
    Radio copy = r.rows.at(1);
    copy.bssid += QLatin1Char('x');
    copy.dbm += 1;
    stronger.rows.append(copy);
    w.ingest(stronger);
    top = leaders(&w);
    if (top.size() != 3 || top.at(1).bssid != copy.bssid || w.selected != r.rows.at(0).bssid) return false;
    w.band->setCurrentText("6");
    if (w.filtered.size() != 3 || !w.selected.isEmpty()) return false;
    w.band->setCurrentIndex(0);
    return true;
}
}
