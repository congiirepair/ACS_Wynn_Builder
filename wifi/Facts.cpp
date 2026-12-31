#include "Lab.h"

namespace Wifi {
QList<QStringList> radioFacts(const Lab *lab, const Radio &r)
{
    auto number = [](int v, int unknown) { return v == unknown ? QString() : QString::number(v); };
    auto dbm = [](int v) { return v == -128 ? QString() : QString::number(v) + QStringLiteral(" dBm"); };
    auto pct = [](int v) { return v == -1 ? QString() : QString::number(v) + QLatin1Char('%'); };
    auto mhz = [](int v) { return v > 0 ? QString::number(v) + QStringLiteral(" MHz") : QString(); };
    QList<QPair<qint64, int>> samples;
    if (lab && !r.bssid.isEmpty()) samples = lab->history.value(r.bssid);
    int lo = 0, hi = 0, valid = 0;
    for (const auto &s : samples) {
        if (s.second == -128) continue;
        if (!valid) lo = hi = s.second;
        else { lo = qMin(lo, s.second); hi = qMax(hi, s.second); }
        ++valid;
    }
    const QString range = valid ? QStringLiteral("%1 to %2 dBm").arg(lo).arg(hi) : QString();
    const QString cw = r.center > 0 && r.width > 0 ? QStringLiteral("%1/%2 MHz").arg(r.center).arg(r.width) : QString();
    const QString seen = r.stamp > 0 ? QDateTime::fromMSecsSinceEpoch(r.stamp).toString(QStringLiteral("HH:mm:ss")) : QString();
    const QString beacon = r.beaconTU > 0 ? QString::number(r.beaconTU) + QStringLiteral(" TU") : QString();
    const QString rate = r.maxRate > 0 ? QString::number(r.maxRate, 'g', 15) + QStringLiteral(" Mbps") : QString();
    const QString basic = r.basicRates.isEmpty() ? QString() : r.basicRates + QStringLiteral(" Mbps");
    const QString ssid = r.ssid.isEmpty() ? QStringLiteral("(hidden)") : r.ssid;
    return {
        {QStringLiteral("SSID"), ssid, QStringLiteral("BSSID"), r.bssid},
        {QStringLiteral("Signal"), dbm(r.dbm), QStringLiteral("Channel"), r.channel > 0 ? QString::number(r.channel) : QString()},
        {QStringLiteral("Quality"), pct(r.quality), QStringLiteral("Primary frequency"), mhz(r.mhz)},
        {QStringLiteral("dBm range"), range, QStringLiteral("Center/width"), cw},
        {QStringLiteral("Samples"), samples.isEmpty() ? QString() : QString::number(samples.size()), QStringLiteral("PHY"), r.phy},
        {QStringLiteral("Last seen"), seen, QStringLiteral("Security"), r.security},
        {QStringLiteral("AP station count"), number(r.stations, -1), QStringLiteral("Management protection"), r.pmf},
        {QStringLiteral("AP load"), pct(r.load), QStringLiteral("Beacon"), beacon},
        {QStringLiteral("Linked at reading"), r.linked ? QStringLiteral("Yes") : QStringLiteral("Not reported"), QStringLiteral("Country"), r.country},
        {QStringLiteral("Legacy rate"), rate, QStringLiteral("Basic rates"), basic}
    };
}
} // namespace Wifi
