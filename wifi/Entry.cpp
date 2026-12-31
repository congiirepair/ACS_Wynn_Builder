#include "Native.h"
#include "Model.h"

namespace Wifi {

Radio fromEntry(const WLAN_BSS_ENTRY &e, const QByteArray &ies)
{
    Radio r;

    const ULONG ssidLimit = static_cast<ULONG>(sizeof(e.dot11Ssid.ucSSID));
    const int ssidLength = static_cast<int>(qMin(e.dot11Ssid.uSSIDLength, ssidLimit));
    const QString rawSsid = QString::fromUtf8(
        reinterpret_cast<const char *>(e.dot11Ssid.ucSSID), ssidLength);

    QString ssid;
    ssid.reserve(rawSsid.size());
    for (const QChar ch : rawSsid) {
        const QChar::Category category = ch.category();
        if (category == QChar::Other_Control || category == QChar::Other_Format)
            continue;
        ssid.append(ch);
    }
    r.ssid = ssid;
    r.bssid = mac(e.dot11Bssid);

    const int mhz = static_cast<int>(e.ulChCenterFrequency / 1000UL);
    r.mhz = mhz;
    r.band = bandFor(mhz);
    r.channel = channelFor(mhz);

    r.security = (e.usCapabilityInformation & 0x0010u)
        ? QStringLiteral("Protected")
        : QStringLiteral("Open");

    const int phyType = static_cast<int>(e.dot11BssPhyType);
    switch (phyType) {
    case 7:
        r.phy = QStringLiteral("WiFi 4");
        break;
    case 8:
        r.phy = QStringLiteral("WiFi 5");
        break;
    case 10:
        r.phy = QStringLiteral("WiFi 6");
        break;
    case 11:
        r.phy = QStringLiteral("WiFi 7");
        break;
    default:
        r.phy = (phyType >= 1 && phyType <= 6)
            ? QStringLiteral("802.11 legacy")
            : QStringLiteral("unknown");
        break;
    }

    if (e.lRssi >= -127 && e.lRssi <= -1)
        r.dbm = static_cast<int>(e.lRssi);

    if (e.uLinkQuality <= 100UL)
        r.quality = static_cast<int>(e.uLinkQuality);

    constexpr quint64 kFileTimeEpoch = 116444736000000000ULL;
    constexpr quint64 kMinEpochMs = 946684800000ULL;
    constexpr quint64 kMaxEpochMs = 4102444800000ULL;
    if (e.ullHostTimestamp >= kFileTimeEpoch) {
        const quint64 unix100ns = e.ullHostTimestamp - kFileTimeEpoch;
        const quint64 epochMs = unix100ns / 10000ULL;
        if (epochMs >= kMinEpochMs && epochMs <= kMaxEpochMs)
            r.stamp = static_cast<qint64>(epochMs);
    }

    r.beaconTU = int(e.usBeaconPeriod);
    decode(r, ies);
    return r;
}

} // namespace Wifi
