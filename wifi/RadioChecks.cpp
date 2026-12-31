#include "Model.h"
#include "Native.h"
#include <QList>
#include <QVariant>

namespace Wifi {
QVariant overlap(const QList<Radio>&, const QList<Radio>&);
Radio fromEntry(const WLAN_BSS_ENTRY &, const QByteArray &);

bool radioChecks() {
    Radio a{}; a.band = "5"; a.channel = 36; a.mhz = 5180;
    decode(a, QByteArray::fromHex("c005012a000000"));
    Radio b{}; b.band = "6"; b.channel = 5; b.mhz = 5975;
    decode(b, QByteArray::fromHex("ff0c240000020000000502070000"));

    a.bssid = "F0:0D:AC:00:00:01";

    Radio ht{};
    ht.band = "2.4";
    ht.channel = 6;
    ht.mhz = 2437;
    decode(ht, QByteArray::fromHex("3d160605"
                                  "00000000"
                                  "00000000"
                                  "00000000"
                                  "00000000"
                                  "00000000"));

    Radio c = a;
    c.bssid = "F0:0D:AC:00:00:02";
    c.channel = 44;
    c.mhz = 5220;

    const bool sameCenter = overlap({a}, {a, c}).toInt() == 1;
    c.center += 80;
    const bool farCenter = overlap({a}, {a, c}).toInt() == 0;

    WLAN_BSS_ENTRY e{};
    e.ulChCenterFrequency = 5180000;
    e.uLinkQuality = 80;
    e.lRssi = -61;
    e.dot11Bssid[5] = 0xab;
    e.ullHostTimestamp = 116444736000000000ULL + 1700000000000ULL * 10000ULL;

    const Radio r = fromEntry(e, {});
    if (r.bssid != "00:00:00:00:00:AB" || r.dbm != -61 ||
        r.stamp != 1700000000000LL || r.channel != 36 || r.quality != 80) {
        return false;
    }

    return a.width == 80 && a.center == 5210 &&
           b.width == 80 && b.center == 5985 &&
           ht.center == 2447 && ht.width == 40 &&
           sameCenter && farCenter;
}
}
