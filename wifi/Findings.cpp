#include "Model.h"

#include <QMap>
#include <QPair>
#include <QSet>
#include <QStringList>
#include <algorithm>

namespace Wifi {

QStringList findings(const QList<Radio> &rows)
{
    QStringList out;
    if (rows.isEmpty())
        return out;

    auto oneLine = [](QString text) {
        text.replace(QLatin1Char('\r'), QLatin1Char(' '));
        text.replace(QLatin1Char('\n'), QLatin1Char(' '));
        text.replace(QLatin1Char('\t'), QLatin1Char(' '));
        return text.trimmed();
    };

    auto radioLabel = [&oneLine](const Radio &r) {
        const QString ssid = oneLine(r.ssid);
        const QString bssid = oneLine(r.bssid);
        QString label = ssid.isEmpty() ? QStringLiteral("hidden SSID") : ssid;
        if (!bssid.isEmpty())
            label += QStringLiteral(" [%1]").arg(bssid);
        return label;
    };

    auto knownSecurity = [](const QString &security) {
        const QString value = security.trimmed();
        if (value.isEmpty() || value == QStringLiteral("?") || value == QStringLiteral("-"))
            return false;
        if (value.compare(QStringLiteral("unknown"), Qt::CaseInsensitive) == 0
            || value.compare(QStringLiteral("n/a"), Qt::CaseInsensitive) == 0)
            return false;
        return true;
    };

    int missingLoad = 0;
    for (const Radio &r : rows) {
        if (r.load < 0)
            ++missingLoad;
    }
    if (missingLoad > 0) {
        if (missingLoad == static_cast<int>(rows.size())) {
            out << QStringLiteral("No APs reported channel utilization.");
        } else {
            out << QStringLiteral("Utilization unavailable for %1 of %2 radios.")
                       .arg(missingLoad)
                       .arg(static_cast<int>(rows.size()));
        }
    }

    for (const Radio &r : rows) {
        if (r.dbm != -128 && r.dbm < -70) {
            out << QStringLiteral("Low RSSI: %1 at %2 dBm is below -70 dBm (heuristic, not proof of outage); verify coverage.")
                       .arg(radioLabel(r))
                       .arg(r.dbm);
        }
        if (r.load >= 70) {
            out << QStringLiteral("High AP advertised load/utilization: %1 at %2% (>=70% advertised, not measured airtime); check AP capacity.")
                       .arg(radioLabel(r))
                       .arg(r.load);
        }
        if (r.security == QStringLiteral("Open")) {
            out << QStringLiteral("Open security: %1 uses Open; treat as untrusted and avoid sensitive traffic.")
                       .arg(radioLabel(r));
        }
        if (r.band == QStringLiteral("2.4") && r.width > 20) {
            out << QStringLiteral("2.4 GHz wide channel: %1 uses %2 MHz; prefer 20 MHz in 2.4 GHz to reduce contention.")
                       .arg(radioLabel(r))
                       .arg(r.width);
        }
    }

    QMap<QString, QSet<QString>> securityBySsid;
    for (const Radio &r : rows) {
        if (r.ssid.isEmpty() || !knownSecurity(r.security))
            continue;
        const QString sec = oneLine(r.security);
        if (sec.isEmpty())
            continue;
        securityBySsid[r.ssid].insert(sec);
    }
    for (auto it = securityBySsid.cbegin(); it != securityBySsid.cend(); ++it) {
        if (it.value().size() < 2)
            continue;
        QStringList values;
        for (const QString &value : it.value())
            values.append(value);
        std::sort(values.begin(), values.end());
        out << QStringLiteral("SSID %1 has a security mix: %2 (%3 values); verify whether the difference is intentional.")
                   .arg(oneLine(it.key()))
                   .arg(values.join(QStringLiteral(", ")))
                   .arg(static_cast<int>(values.size()));
    }

    QMap<QPair<QString, int>, QSet<QString>> bssidsByChannel;
    for (const Radio &r : rows) {
        if (r.channel <= 0)
            continue;
        if (r.band != QStringLiteral("2.4") && r.band != QStringLiteral("5") && r.band != QStringLiteral("6"))
            continue;
        const QString bssid = oneLine(r.bssid).toLower();
        if (bssid.isEmpty())
            continue;
        bssidsByChannel[qMakePair(r.band, r.channel)].insert(bssid);
    }
    for (auto it = bssidsByChannel.cbegin(); it != bssidsByChannel.cend(); ++it) {
        if (it.value().size() < 2)
            continue;
        const int count = static_cast<int>(it.value().size());
        out << QStringLiteral("Same channel (cochannel): %1 GHz channel %2 has %3 distinct BSSIDs (not necessarily separate APs); count is not airtime.")
                   .arg(it.key().first)
                   .arg(it.key().second)
                   .arg(count);
    }

    if (out.size() > 40)
        out = out.mid(0, 40);
    return out;
}

} // namespace Wifi
