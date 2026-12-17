#pragma once
#include <QStringList>
#include <QPair>

// Tab and wizard indices are shared. Keep the two existing sites in place.
enum ArubaSite { WynnEncore, Stations, WynnTowers };

struct ArubaTarget {
    QString ip;
    QString path;
    QString role;
    QString forwardMode;
};

struct ApGroupData {
    QStringList wynnLegacy;
    QStringList encoreMain;
    QStringList wynnExpansion;
    QStringList wynnMisc;
    QList<QPair<QString, QStringList>> towersCategories;
    QStringList redRock;
    QStringList gvr;
    QStringList durango;
    QStringList stationsMisc;
    QStringList ciscoInterfaces;

    ArubaTarget wynn{"172.25.78.148", "/md/WYNN-ENCORE-CONV", "50Mbps-Per-User", "tunnel"};
    ArubaTarget stations{"24.120.186.116", "/mm", "50Mbps-Per-User", "decrypt-tunnel"};
    ArubaTarget towers;
    QString ciscoControllerIp = "98.173.86.102";

    ArubaTarget target(int site) const {
        switch (site) {
            case WynnEncore:
                return wynn;
            case Stations:
                return stations;
            case WynnTowers:
                return towers;
            default:
                return {};
        }
    }
};
