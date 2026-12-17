#pragma once

#include <QImage>
#include <QString>
#include <QMap>
#include <QStringList>

class QWidget;

namespace OrderImport {
struct VenueCatalog {
    QMap<QString, QString> rooms; // Controller AP name -> display name
    QMap<QString, QStringList> buyouts;
    int selectedCount = 0;
    // Used only for a wrong-tab hint. Never applied to this controller.
    QMap<QString, QStringList> otherAreas;
    QString otherTab;
};
struct Coverage {
    QStringList buyouts, groups;
    bool keepCurrent = false;
    bool matched() const {
        return !buyouts.isEmpty() || !groups.isEmpty();
    }
};
struct Order {
    QStringList venues, roomLabels, noteLines;
    Coverage coverage;
    bool venueUncertain = false;
    bool verifyGroup = false;
    QStringList conflictingGroups;
    QString number, company, ssid, password, removal, devices;
    QString error;
    bool uncertain = false;
};
Order parse(const QString &text);
Order parseScreenshot(const QStringList &lines, const VenueCatalog &catalog);
Coverage matchCoverage(const Order &order, const VenueCatalog &catalog);
Order reconcileScans(Order first, Order second, const VenueCatalog &catalog);
Order recognize(const QImage &image, const VenueCatalog &catalog = {});
bool review(QWidget *parent, const QString &target, bool cisco, Order &order, const VenueCatalog &catalog,
            const QImage &screenshot = {});
}
