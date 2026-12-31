#include "Lab.h"
#include "Graph.h"
#include <QDateTime>
#include <QHash>

namespace Wifi {

void fillRadioDetails(Lab *);

void Lab::fillNetworks() {
    const QStringList cols{QStringLiteral("SSID"), QStringLiteral("dBm"), QStringLiteral("GHz"), QStringLiteral("Channel"), QStringLiteral("Width MHz"), QStringLiteral("Security"), QStringLiteral("WiFi PHY"), QStringLiteral("BSSID"), QStringLiteral("Load %"), QStringLiteral("Stations"), QStringLiteral("Quality %"), QStringLiteral("Legacy Mbps"), QStringLiteral("Last seen")};
    const bool firstSetup = net->columnCount() != int(cols.size());
    if (firstSetup) tableSetup(net, cols);
    net->horizontalHeaderItem(0)->setToolTip(QStringLiteral("Double-click a radio for AP details. NEW means absent from the last scan."));
    QString keep = focusKey;
    QString strongest; int peak = -128;
    for (const Radio &r : filtered) if (r.dbm != -128 && r.dbm > peak) { peak = r.dbm; strongest = r.bssid; }
    const int widths[] = {156, 65, 67, 80, 95, 165, 95, 160, 92, 90, 98, 130, 115};
    QSignalBlocker block(net);
    const int count = int(filtered.size());
    net->setSortingEnabled(false); net->setRowCount(count);
    for (int row = 0; row < count; ++row) {
        const Radio &r = filtered.at(row);
        QString name = r.ssid.isEmpty() ? QStringLiteral("(hidden)") : r.ssid;
        if (r.fresh) name.prepend(QStringLiteral("[NEW] "));
        if (r.linked) name += QStringLiteral(" [linked]");
        cell(net, row, 0, name); net->item(row, 0)->setData(Qt::UserRole, r.bssid);
        cell(net, row, 1, r.dbm == -128 ? QVariant() : QVariant(r.dbm)); cell(net, row, 2, r.mhz ? QVariant(r.mhz / 1000.0) : QVariant());
        cell(net, row, 3, r.channel ? QVariant(r.channel) : QVariant()); cell(net, row, 4, r.width ? QVariant(r.width) : QVariant());
        cell(net, row, 5, QVariant(r.security)); cell(net, row, 6, QVariant(r.phy)); cell(net, row, 7, QVariant(r.bssid));
        cell(net, row, 8, r.load >= 0 ? QVariant(r.load) : QVariant()); cell(net, row, 9, r.stations >= 0 ? QVariant(r.stations) : QVariant());
        cell(net, row, 10, r.quality >= 0 ? QVariant(r.quality) : QVariant()); cell(net, row, 11, r.maxRate > 0 ? QVariant(r.maxRate) : QVariant());
        cell(net, row, 12, r.stamp > 0 ? QVariant(QDateTime::fromMSecsSinceEpoch(r.stamp).toLocalTime().toString(QStringLiteral("HH:mm:ss"))) : QVariant());
    }
    net->setSortingEnabled(true);
    if (firstSetup) {
        net->sortByColumn(1, Qt::DescendingOrder);
        for (int c = 0; c < 13; ++c) net->setColumnWidth(c, widths[c]);
    }
    int pick = -1, fallback = -1;
    for (int row = 0; row < net->rowCount(); ++row) {
        const QString id = net->item(row, 0)->data(Qt::UserRole).toString();
        if (id == keep) pick = row;
        if (!strongest.isEmpty() && id == strongest) fallback = row;
    }
    if (!keep.isEmpty() && pick < 0) {
        net->clearSelection();
        net->setCurrentCell(-1, -1);
        selected.clear();
        detail->setText(QStringLiteral("Focus %1 not visible \u00b7 clear filters or select another radio.").arg(keep));
        fillRadioDetails(this);
        plot->update();
        trend->update();
        mini->update();
        return;
    }
    if (pick < 0) pick = fallback;
    if (pick < 0 && net->rowCount()) pick = 0;
    if (pick >= 0) { net->setCurrentCell(pick, 0); net->selectRow(pick); }
    focusRadio();
}

void Lab::focusRadio() {
    const int row = net->currentRow();
    selected = (row >= 0 && net->item(row, 0)) ? net->item(row, 0)->data(Qt::UserRole).toString() : QString();
    if (!selected.isEmpty()) focusKey = selected;
    const Radio *radio = nullptr;
    for (const Radio &r : filtered) if (r.bssid == selected) { radio = &r; break; }
    if (!radio) {
        detail->setText(QStringLiteral("Select a network. Load is AP-reported. Legacy rates are not throughput. A dash means unavailable."));
    } else {
        const QString name = radio->ssid.isEmpty() ? QStringLiteral("(hidden)") : radio->ssid;
        detail->setText(QStringLiteral("%1 | %2 dBm | BSSID %3 | Channel %4 | Center %5 MHz | Width %6 MHz\nSelect a row or channel outline to follow it. Dashed needle = unknown width.")
            .arg(name, radio->dbm == -128 ? QStringLiteral("?") : QString::number(radio->dbm))
            .arg(radio->bssid)
            .arg(radio->channel > 0 ? QString::number(radio->channel) : QStringLiteral("?"))
            .arg(radio->center > 0 ? QString::number(radio->center) : QStringLiteral("?"))
            .arg(radio->width > 0 ? QString::number(radio->width) : QStringLiteral("?")));
    }
    QHash<QString, int> roles;
    roles.reserve(int(filtered.size()));
    for (const Radio &r : filtered)
        roles.insert(r.bssid, radio ? relation(*radio, r) : 0);
    for (int i = 0; i < net->rowCount(); ++i) {
        QTableWidgetItem *idItem = net->item(i, 0);
        QTableWidgetItem *dbmItem = net->item(i, 1);
        if (!idItem || !dbmItem) continue;
        const int role = roles.value(idItem->data(Qt::UserRole).toString(), 0);
        if (dbmItem->isSelected()) {
            dbmItem->setForeground(QBrush());
            continue;
        }
        dbmItem->setForeground(role ? QBrush(ink(role)) : QBrush(QColor(QStringLiteral("#e2ebf0"))));
    }
    fillRadioDetails(this);
    plot->update(); trend->update(); mini->update();
}

} // namespace Wifi
