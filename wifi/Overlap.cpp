#include "Model.h"
namespace Wifi {
QVariant overlap(const QList<Radio>& group, const QList<Radio>& all) {
    QSet<QString> skip, hit;
    for (const Radio &g : group) if (!g.bssid.isEmpty()) skip.insert(g.bssid);
    bool known = false;
    for (const Radio &g : group) {
        if (g.width <= 0 || g.center <= 0) continue;
        known = true;
        for (const Radio &r : all) {
            if (r.bssid.isEmpty() || skip.contains(r.bssid) || r.band != g.band || r.width <= 0 || r.center <= 0) continue;
            if (2 * qAbs(g.center - r.center) < g.width + r.width) hit.insert(r.bssid);
        }
    }
    return known ? QVariant::fromValue(static_cast<int>(hit.size())) : QVariant();
}
}
