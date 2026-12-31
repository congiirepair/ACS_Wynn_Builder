#include "Lab.h"
namespace Wifi {
void Lab::fillDiff()
{
    if (!diff) return;
    const QString arrow = QString(QChar(0x2192));
    const QString sep = QStringLiteral(" ") + arrow + QStringLiteral(" ");
    if (diff->columnCount() != 8)
        tableSetup(diff, {QStringLiteral("SSID"), QStringLiteral("BSSID"), QStringLiteral("Config"),
            QStringLiteral("Before dBm"), QStringLiteral("After dBm"), QStringLiteral("Delta dB"),
            QStringLiteral("Channel before ") + arrow + QStringLiteral(" after"),
            QStringLiteral("Security before ") + arrow + QStringLiteral(" after")});
    const bool sorting = diff->isSortingEnabled();
    diff->setSortingEnabled(false);
    diff->clearSpans();
    diff->setRowCount(0);
    if (baseline.rows.isEmpty()) {
        diff->insertRow(0);
        cell(diff, 0, 0, QStringLiteral("Save a survey, scan again, then choose Compare above to open the earlier file."));
        diff->setSpan(0, 0, 1, diff->columnCount());
        if (QTableWidgetItem *help = diff->item(0, 0))
            help->setFlags(help->flags() & ~Qt::ItemIsSelectable);
    }
    if (!baseline.rows.isEmpty()) {
        QMap<QString, Radio> after;
        for (const Radio &r : data.rows) after.insert(r.bssid, r);
        QSet<QString> seen;
        auto ch = [](const Radio *r) {
            if (!r) return QString();
            int c = r->channel;
            if (c <= 0 && r->mhz > 0) c = channelFor(r->mhz);
            if (c <= 0) return QString();
            QString b = r->band;
            if (b.isEmpty() && r->mhz > 0) b = bandFor(r->mhz);
            return b.isEmpty() ? QString::number(c) : QString::number(c) + QStringLiteral(" (") + b + QLatin1Char(')');
        };
        auto dbm = [](const Radio *r) { return r && r->dbm > -128 ? QVariant(r->dbm) : QVariant(); };
        auto add = [&](const Radio *b, const Radio *a) {
            const bool hasA = a != nullptr, hasB = b != nullptr;
            const QString status = !hasB ? QStringLiteral("New") : !hasA ? QStringLiteral("Missing")
                : (b->ssid != a->ssid || b->mhz != a->mhz || b->width != a->width || b->security != a->security)
                    ? QStringLiteral("Changed") : QStringLiteral("Same");
            const Radio *shown = hasA ? a : b;
            const int row = diff->rowCount();
            diff->insertRow(row);
            cell(diff, row, 0, shown->ssid);
            cell(diff, row, 1, shown->bssid);
            cell(diff, row, 2, status);
            cell(diff, row, 3, dbm(b));
            cell(diff, row, 4, dbm(a));
            cell(diff, row, 5, (b && a && b->dbm > -128 && a->dbm > -128) ? QVariant(a->dbm - b->dbm) : QVariant());
            cell(diff, row, 6, ch(b) + sep + ch(a));
            cell(diff, row, 7, (b ? b->security : QString()) + sep + (a ? a->security : QString()));
        };
        for (const Radio &b : baseline.rows) {
            if (seen.contains(b.bssid)) continue;
            seen.insert(b.bssid);
            auto it = after.constFind(b.bssid);
            add(&b, it == after.constEnd() ? nullptr : &it.value());
        }
        for (const Radio &a : data.rows) {
            if (seen.contains(a.bssid)) continue;
            seen.insert(a.bssid);
            add(nullptr, &a);
        }
    }
    if (sorting) diff->setSortingEnabled(true);
    diff->resizeColumnsToContents();
}
}
