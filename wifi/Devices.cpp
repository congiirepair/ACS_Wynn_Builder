#include "Lab.h"
namespace Wifi {
QList<QStringList> knownDevices(int index);
void addDevices(Lab *lab) {
    auto *page = new QWidget(lab);
    auto *layout = new QVBoxLayout(page);
    auto *notice = new QLabel("Shows existing Windows neighbor records for the selected adapter, not a complete WiFi client list. Entries can be stale. Nothing is probed or saved.", page);
    notice->setWordWrap(true);
    auto *read = new QPushButton("Read local cache", page);
    auto *table = new QTableWidget(page);
    tableSetup(table, QStringList{"IP address", "Hardware address", "Cache state"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    auto *note = new QLabel(page);
    note->setWordWrap(true);
    layout->addWidget(notice);
    layout->addWidget(read);
    layout->addWidget(table, 1);
    layout->addWidget(note);
    lab->tabs->addTab(page, "Local devices");
    auto clear = [table, note] { table->setSortingEnabled(false); table->setRowCount(0); table->setSortingEnabled(true); note->clear(); };
    QObject::connect(lab->adapter, &QComboBox::currentIndexChanged, page, [clear](int) { clear(); });
    QObject::connect(lab->sample, &QPushButton::clicked, page, [clear] { clear(); });
    QObject::connect(lab->load, &QPushButton::clicked, page, [clear] { clear(); });
    QObject::connect(read, &QPushButton::clicked, page, [=] {
        note->clear();
        if (lab->demoMode || lab->property("fromFile").toBool()) {
            clear();
            note->setText("Choose a live adapter to read the local neighbor cache.");
            return;
        }
        const auto rows = knownDevices(lab->adapter->currentIndex());
        const int count = int(rows.size());
        table->setSortingEnabled(false);
        table->setRowCount(count);
        for (int r = 0; r < count; ++r) {
            const auto &row = rows.at(r);
            cell(table, r, 0, row.value(0));
            cell(table, r, 1, row.value(1));
            cell(table, r, 2, row.value(2));
        }
        table->setSortingEnabled(true);
        if (rows.isEmpty())
            note->setText("No cached neighbor records found for the selected adapter.");
    });
}
} // namespace Wifi