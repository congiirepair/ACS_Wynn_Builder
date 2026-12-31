#include "Graph.h"

namespace Wifi {
bool graphChecks() {
    Radio t;
    t.bssid = QStringLiteral("aa");
    t.band = bandFor(2437);
    t.mhz = 2437; t.channel = 6; t.width = 20; t.center = 2437;
    if (relation(t, t) != 1) return false;
    Radio r = t;
    r.bssid = QStringLiteral("bb");
    if (relation(t, r) != 2) return false;
    r = t; r.bssid = QStringLiteral("bb"); r.channel = 8; r.mhz = 2447; r.center = 2447;
    if (relation(t, r) != 3) return false;
    r = t; r.bssid = QStringLiteral("bb"); r.channel = 10; r.mhz = 2457; r.center = 2457;
    if (relation(t, r) != 0) return false;
    r = t; r.bssid = QStringLiteral("bb"); r.channel = 11; r.mhz = 2462; r.center = 2462;
    if (relation(t, r) != 0) return false;
    r = t; r.bssid = QStringLiteral("bb"); r.channel = 8; r.mhz = 2447; r.center = 2447; r.width = 0;
    if (relation(t, r) != 0) return false;
    r = t; r.bssid = QStringLiteral("bb"); r.band = bandFor(5180); r.mhz = 5180; r.channel = 36; r.center = 5180;
    if (relation(t, r) != 0) return false;
    Radio a = t;
    a.band = bandFor(5180); a.mhz = 5180; a.channel = 36; a.width = 80; a.center = 5210;
    Radio b = a;
    b.bssid = QStringLiteral("bb"); b.mhz = 5220; b.channel = 44;
    if (relation(a, b) != 2) return false;
    return true;
}
}
