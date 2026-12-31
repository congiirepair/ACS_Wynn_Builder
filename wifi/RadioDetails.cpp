#include "Lab.h"
namespace Wifi {
QList<QStringList> radioFacts(const Lab *, const Radio &);
void addRadioDetails(Lab *lab) {
    auto *t = new QTableWidget;
    t->setObjectName("radioFacts");
    tableSetup(t, {"Radio", "Reading", "Configuration", "Advertised / observed"});
    t->setSortingEnabled(false);
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->horizontalHeader()->setStretchLastSection(false);
    t->verticalHeader()->setDefaultSectionSize(24);
    lab->tabs->insertTab(1, t, "AP details");
    QObject::connect(lab->net, &QTableWidget::cellDoubleClicked, lab,
                     [lab, t](int, int) { lab->tabs->setCurrentWidget(t); });
}
void fillRadioDetails(Lab *lab) {
    auto *t = lab->tabs->findChild<QTableWidget *>("radioFacts");
    if (!t) return;
    t->clearSpans();
    t->clearContents();
    t->setRowCount(0);
    const Radio *sel = nullptr;
    for (const Radio &r : lab->filtered)
        if (!lab->selected.isEmpty() && r.bssid == lab->selected) { sel = &r; break; }
    if (!sel) {
        t->setRowCount(1);
        cell(t, 0, 0, QStringLiteral("Select a radio in Networks"));
        t->setSpan(0, 0, 1, 4);
        return;
    }
    const auto facts = radioFacts(lab, *sel);
    t->setRowCount(facts.size());
    for (int r = 0; r < facts.size(); ++r) {
        for (int c = 0; c < 4; ++c) {
            const QString v = facts[r].value(c);
            cell(t, r, c, v.isEmpty() ? QString(QChar(0x2014)) : v);
            if (c == 0 || c == 2) t->item(r, c)->setForeground(QColor("#a0bad1"));
        }
    }
    if (t->rowCount() > 0) t->item(0, 1)->setForeground(QColor("#71ccff"));
}
} // namespace Wifi
