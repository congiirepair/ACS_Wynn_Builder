#include "Lab.h"
#include <QColor>
namespace Wifi {
void fillGroups(Lab *);
void Lab::refresh() {
    const QStringList terms = (query ? query->text().simplified() : QString()).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const int bi = band ? band->currentIndex() : 0, si = security ? security->currentIndex() : 0;
    const QString bt = band ? band->currentText() : QString();
    QSet<QString> names; QString connected; int strongest = -128;
    filtered.clear();
    for (const Radio &r : data.rows) {
        bool ok = true;
        for (const QString &t : terms) {
            bool num = false; const int ch = t.toInt(&num);
            ok = ok && ((num && ch == r.channel) || r.ssid.contains(t, Qt::CaseInsensitive) || r.bssid.contains(t, Qt::CaseInsensitive));
        }
        if (!ok || (bi > 0 && r.band.compare(bt, Qt::CaseInsensitive) != 0)) continue;
        const bool open = r.security.compare(QStringLiteral("Open"), Qt::CaseInsensitive) == 0;
        if ((si == 1 && !open) || (si == 2 && open)) continue;
        filtered.append(r);
        if (!r.ssid.isEmpty()) names.insert(r.ssid);
        if (r.linked && connected.isEmpty()) connected = r.ssid;
        if (r.dbm > strongest && r.dbm < 0) strongest = r.dbm;
    }
    fillNetworks(); fillChannels(); fillGroups(this); fillDiff();
    if (advice) {
        advice->clear();
        const QStringList flags = findings(filtered);
        for (const QString &line : flags) {
            QListWidgetItem *item = new QListWidgetItem(line, advice);
            if (line.startsWith(QStringLiteral("Low RSSI")) || line.startsWith(QStringLiteral("High AP")))
                item->setForeground(QColor(QStringLiteral("#ffd28a")));
            else if (line.startsWith(QStringLiteral("Open security")))
                item->setForeground(QColor(QStringLiteral("#ffad9c")));
            else if (line.startsWith(QStringLiteral("Same channel")))
                item->setForeground(QColor(QStringLiteral("#8ad6ff")));
        }
        if (flags.isEmpty()) {
            if (data.rows.isEmpty())
                advice->addItem(QStringLiteral("Scan now or open a saved survey to check signal, channel use and security."));
            else if (filtered.isEmpty())
                advice->addItem(QStringLiteral("No matching radios. Clear the filters."));
            else
                advice->addItem(QStringLiteral("No flags in these readings. This does not measure throughput or non-WiFi interference."));
        }
    }
    if (plot) plot->update(); if (trend) trend->update();
    QStringList s;
    if (demoMode || data.adapter.startsWith(QStringLiteral("Sample")))
        s << QStringLiteral("SAMPLE");
    else if (property("fromFile").toBool())
        s << QStringLiteral("SAVED");
    else if (data.cached)
        s << QStringLiteral("CACHED");
    s << QStringLiteral("%1 / %2 BSSIDs").arg(filtered.size()).arg(data.rows.size()) << QStringLiteral("%1 named SSIDs").arg(names.size());
    if (!connected.isEmpty()) s << QStringLiteral("Connected: %1").arg(connected);
    if (strongest > -128) s << QStringLiteral("Strongest: %1 dBm").arg(strongest);
    if (!data.link.isEmpty()) s << data.link;
    if (summary) {
        summary->setText(s.join(QStringLiteral(" | ")));
        summary->setToolTip(QStringLiteral("Link rates are negotiated adapter speeds, not measured throughput."));
    }
}
}
