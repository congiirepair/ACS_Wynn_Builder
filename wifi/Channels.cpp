#include "Lab.h"
namespace Wifi {
QVariant overlap(const QList<Radio> &group, const QList<Radio> &all);
void Lab::fillChannels()
{
    if (channels->columnCount() == 0)
        tableSetup(channels, {"GHz","Channel","MHz","BSSIDs","Peak dBm","Peak load %","Overlap (known)"});
    QMap<int, QList<Radio>> groups;
    for (const Radio &r : filtered)
        if (r.channel > 0) groups[r.mhz].append(r);
    channels->setSortingEnabled(false);
    channels->setRowCount(groups.size());
    int row = 0;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it, ++row) {
        const QList<Radio> &g = it.value();
        const Radio &first = g.first();
        QSet<QString> bssids;
        int dbm = -128, load = -1;
        for (const Radio &r : g) {
            bssids.insert(r.bssid);
            if (r.dbm != -128 && (dbm == -128 || r.dbm > dbm)) dbm = r.dbm;
            if (r.load != -1 && r.load > load) load = r.load;
        }
        cell(channels,row,0,first.band); cell(channels,row,1,first.channel); cell(channels,row,2,first.mhz);
        cell(channels,row,3,bssids.size());
        cell(channels,row,4,dbm == -128 ? QVariant() : QVariant(dbm)); cell(channels,row,5,load == -1 ? QVariant() : QVariant(load));
        cell(channels,row,6,overlap(g,filtered));
    }
    channels->setSortingEnabled(true);
    channels->resizeColumnsToContents();
}
} // namespace Wifi