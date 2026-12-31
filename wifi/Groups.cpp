#include "Lab.h"
namespace Wifi {
void addGroups(Lab *lab)
{
    auto *table = new QTableWidget;
    table->setObjectName("essGroups");
    tableSetup(table, {"SSID", "Radios", "Bands (GHz)", "Best dBm", "Weakest dBm", "Security"});
    lab->tabs->addTab(table, "By SSID");
}
void fillGroups(Lab *lab)
{
    auto *table = lab ? lab->findChild<QTableWidget *>("essGroups") : nullptr;
    if (!table) return;
    QMap<QString, QList<const Radio *>> groups;
    for (const Radio &r : lab->filtered) if (!r.ssid.isEmpty()) groups[r.ssid].append(&r);
    table->setSortingEnabled(false); table->clearContents(); table->setRowCount(groups.size());
    int row = 0;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it, ++row) {
        QStringList bands, security; int best = -128, weakest = -128;
        for (const Radio *r : it.value()) {
            bands.append(r->band); security.append(r->security);
            if (r->dbm != -128) {
                best = best == -128 ? r->dbm : qMax(best, r->dbm);
                weakest = weakest == -128 ? r->dbm : qMin(weakest, r->dbm);
            }
        }
        bands.sort(); security.sort(); bands.removeDuplicates(); security.removeDuplicates();
        cell(table, row, 0, it.key()); cell(table, row, 1, it.value().size());
        cell(table, row, 2, bands.join(", ")); cell(table, row, 5, security.join(", "));
        cell(table, row, 3, best == -128 ? QVariant() : QVariant(best));
        cell(table, row, 4, weakest == -128 ? QVariant() : QVariant(weakest));
    }
    table->setSortingEnabled(true); table->resizeColumnsToContents();
}
} // namespace Wifi
