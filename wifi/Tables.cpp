#include "Lab.h"
#include <QColor>

namespace Wifi {

void tableSetup(QTableWidget *table, QStringList columns)
{
    table->setColumnCount(static_cast<int>(columns.size()));
    table->setHorizontalHeaderLabels(columns);
    table->setSortingEnabled(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(34);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
}

void cell(QTableWidget *table, int row, int column, QVariant value)
{
    QTableWidgetItem *item = new QTableWidgetItem;
    const bool missing = value.isNull();
    const QVariant shown = missing ? QVariant(QStringLiteral("\u2014")) : value;
    item->setData(Qt::DisplayRole, shown);
    item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    if (missing) {
        item->setForeground(QColor(QStringLiteral("#91a7b8")));
    }
    item->setToolTip(shown.toString().toHtmlEscaped());
    table->setItem(row, column, item);
}

}
