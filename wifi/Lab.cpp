#include "Lab.h"

namespace Wifi
{

void addGroups(Lab *);
void addDevices(Lab *);
void addRadioDetails(Lab *);

Lab::Lab(QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("lab"));
    setWindowTitle(QStringLiteral("ACS WiFi Diagnostics"));
    setWindowFlags(windowFlags() | Qt::WindowMaximizeButtonHint);
    resize(1240, 800);
    setMinimumSize(930, 600);
    setStyleSheet(Wifi::style());

    build();
    wire();
    fileActions();
    addGroups(this);
    addDevices(this);
    addRadioDetails(this);
    refresh();
    status->setText(QStringLiteral("Choose Scan now for local readings or Sample data to explore offline."));

    connect(scan, &QPushButton::clicked, this, &Lab::startScan);
}

void showLab(QWidget *parent)
{
    Lab w(parent);
    w.exec();
}

} // namespace Wifi
