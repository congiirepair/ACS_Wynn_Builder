#include "Graph.h"
#include <QClipboard>

namespace Wifi {

void graphWire(Lab *lab) {
    lab->plot->setAccessibleName("Channel graph");
    lab->mini->setAccessibleName("Signal history");
    QWidget *corner = new QWidget(lab->tabs);
    QHBoxLayout *row = new QHBoxLayout(corner);
    row->setContentsMargins(0, 0, 0, 0);
    QPushButton *copy = new QPushButton("Copy graph", corner), *expand = new QPushButton("Expand", corner);
    copy->setAutoDefault(false); expand->setAutoDefault(false);
    copy->setObjectName("copyBands"); expand->setObjectName("expandGraphs");
    row->addWidget(copy); row->addWidget(expand);
    lab->tabs->setCornerWidget(corner, Qt::TopRightCorner);
    QObject::connect(copy, &QPushButton::clicked, lab, [lab] {
        QGuiApplication::clipboard()->setPixmap(lab->plot->grab());
        QToolTip::showText(QCursor::pos(), "Channel graph copied");
    });
    QObject::connect(expand, &QPushButton::clicked, lab, [lab] {
        QDialog dialog(lab);
        dialog.setWindowTitle("Channel graphs"); dialog.setModal(true);
        dialog.resize(1150, 720); dialog.setWindowFlag(Qt::WindowMaximizeButtonHint, true);
        dialog.setMinimumWidth(760); dialog.setObjectName("lab");
        QVBoxLayout *layout = new QVBoxLayout(&dialog);
        QWidget *top = makePlot(lab, true), *bottom = makePlot(lab, false);
        layout->addWidget(top); layout->addWidget(bottom);
        QPushButton *close = new QPushButton("Close", &dialog);
        QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
        layout->addWidget(close);
        QTimer timer(&dialog);
        QObject::connect(&timer, &QTimer::timeout, &dialog, [top, bottom] {
            top->update(); bottom->update();
        });
        timer.start(400);
        dialog.exec();
    });
}

} // namespace Wifi
