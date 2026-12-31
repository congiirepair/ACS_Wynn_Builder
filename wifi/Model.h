#pragma once

#include <QtCore>

namespace Wifi {

struct Radio {
    QString ssid, bssid, band, security, phy;
    int mhz = 0, channel = 0, width = 0, center = 0, dbm = -128, load = -1, stations = -1, quality = -1;
    bool linked = false;
    double maxRate = 0;
    qint64 stamp = 0;
    QString country, pmf, basicRates;
    int beaconTU = 0;
    bool fresh = false;
};

struct Reading {
    QList<Radio> rows;
    QString adapter, error;
    bool cached = false;
    QString link;
};

int channelFor(int mhz);
QString bandFor(int mhz);
void decode(Radio &r, const QByteArray &ies);
QString rsn(const QByteArray &body);
QStringList adapters();
Reading survey(int adapterIndex);
Reading demo(int frame);
QStringList findings(const QList<Radio> &rows);
QString saveSurvey(QString path, const Reading &data);
Reading openSurvey(QString path);
QString exportCsv(QString path, const QList<Radio> &rows);

}
