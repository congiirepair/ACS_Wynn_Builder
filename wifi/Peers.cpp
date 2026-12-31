#include "Graph.h"

namespace Wifi {
namespace {
bool better(const Radio &r, const Radio &b, bool have) {
    return !have || r.dbm > b.dbm || (r.dbm == b.dbm && r.bssid < b.bssid);
}
}
QColor ink(int role) {
    return QColor(role == 1 ? "#54AEFF" : role == 2 ? "#FFCA58" : role == 3 ? "#FF6B78" : "#74869E");
}
int relation(const Radio &t, const Radio &r) {
    if (!t.bssid.isEmpty() && t.bssid == r.bssid) return 1;
    const QString a = t.band.trimmed(), b = r.band.trimmed();
    if (!((a == "2.4" || a == "5" || a == "6") && a == b)) return 0;
    if (t.mhz > 0 && t.mhz == r.mhz) return 2;
    const bool ak = t.center > 0 && t.width > 0, bk = r.center > 0 && r.width > 0;
    if (ak && bk && t.center == r.center && t.width == r.width) return 2;
    if (ak && bk && 2 * qAbs(t.center - r.center) < t.width + r.width) return 3;
    return 0;
}
QList<Radio> leaders(const Lab *lab) {
    QList<Radio> out;
    if (!lab || lab->selected.isEmpty()) return out;
    const Radio *t = nullptr;
    for (const Radio &r : lab->filtered) if (!t && r.bssid == lab->selected) t = &r;
    if (!t) return out;
    out.append(*t);
    Radio b2, b3; bool h2 = false, h3 = false;
    for (const Radio &r : lab->filtered) {
        if (r.dbm < -127 || r.dbm > -1) continue;
        const int rel = relation(*t, r);
        if (rel == 2 && better(r, b2, h2)) { b2 = r; h2 = true; }
        else if (rel == 3 && better(r, b3, h3)) { b3 = r; h3 = true; }
    }
    if (h2) out.append(b2);
    if (h3) out.append(b3);
    return out;
}
} // namespace Wifi
