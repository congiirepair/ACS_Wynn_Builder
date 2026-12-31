#include "Lab.h"
#include <QtMath>

namespace Wifi {

Reading demo(int frame) {
    Reading out;
    out.adapter = QStringLiteral("Sample · North Hall");
    const int mhz[] = {2412, 2412, 2422, 2447, 2462, 5180, 5180, 5220, 5745, 5975, 6055, 6135};
    const QString names[] = {QStringLiteral("Summit Guest"), QStringLiteral("Summit Staff"),
                             QStringLiteral("Ballroom"), QStringLiteral("Atrium")};
    const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < 12; ++i) {
        Radio r;
        r.ssid = i == 4 || i == 9 ? QString() : names[i % 4];
        r.bssid = QStringLiteral("02:4C:4F:54:%1:%2")
                      .arg(0x10 + i, 2, 16, QLatin1Char('0'))
                      .arg(0x20 + i * 7, 2, 16, QLatin1Char('0')).toUpper();
        r.mhz = mhz[i];
        r.channel = channelFor(r.mhz);
        r.band = bandFor(r.mhz);
        r.width = 20;
        r.center = r.mhz;
        if (r.mhz == 5180 || r.mhz == 5220) {
            r.width = 80;
            r.center = 5210;
        } else if (r.mhz >= 5925) {
            r.width = 80;
            r.center = r.mhz + 10;
        }
        const int base = i == 0 ? -42
                       : i == 1 ? -53
                       : i == 2 ? -60
                                : -65 - (i - 3);
        const double t = frame - 16.0;
        const double curve = 1.8 * qSin(t * 0.23 + i * 1.7)
                           + 0.9 * qSin(t * 0.41 + i * 2.3);
        r.dbm = qBound(-94, qRound(base + curve), -32);
        const int slot = i % 5;
        r.security = r.mhz >= 5925 ? QStringLiteral("WPA3 Personal")
                   : slot == 3 ? QStringLiteral("Open")
                   : slot == 1 ? QStringLiteral("WPA2/WPA3 Enterprise")
                   : (i % 2 ? QStringLiteral("WPA2 Personal") : QStringLiteral("WPA3 Personal"));
        r.phy = (r.mhz >= 3000 && r.mhz < 5925 && r.width != 80)
                    ? QStringLiteral("WiFi 5")
                    : QStringLiteral("WiFi 6");
        r.linked = i == 0;
        r.stamp = stamp;
        r.load = (i == 4 || i == 9 || i == 11) ? -1 : 8 + (i * 13 + frame * 7) % 82;
        r.stations = r.load < 0 ? -1 : 2 + (i * 7 + frame) % 32;
        r.quality = qBound(0, 100 + (r.dbm + 41) * 2, 100);
        r.maxRate = 54.0;
        r.country = QStringLiteral("US");
        r.beaconTU = 100;
        r.basicRates = QStringLiteral("6, 12, 24");
        if (r.security != QStringLiteral("Open"))
            r.pmf = r.security.startsWith(QStringLiteral("WPA3"))
                        ? QStringLiteral("Required")
                        : QStringLiteral("Capable");
        out.rows.append(r);
    }
    return out;
}

} // namespace Wifi
