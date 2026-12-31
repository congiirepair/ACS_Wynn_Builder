#include "Model.h"

#include <QDateTime>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>

namespace Wifi {

QString saveSurvey(QString path, const Reading &data)
{
    constexpr int maxRows = 4096;
    constexpr qint64 maxBytes = 8LL * 1024 * 1024;

    if (path.trimmed().isEmpty()) {
        return QStringLiteral("Cannot save survey: no file path was provided.");
    }
    if (data.rows.size() > maxRows) {
        return QStringLiteral("Cannot save survey: a survey may contain at most %1 rows.").arg(maxRows);
    }

    QJsonArray rows;
    QJsonObject telemetry;
    for (const Radio &r : data.rows) {
        QJsonObject row;
        row.insert(QStringLiteral("ssid"), r.ssid);
        row.insert(QStringLiteral("bssid"), r.bssid);
        row.insert(QStringLiteral("band"), r.band);
        row.insert(QStringLiteral("security"), r.security);
        row.insert(QStringLiteral("phy"), r.phy);
        row.insert(QStringLiteral("mhz"), r.mhz);
        row.insert(QStringLiteral("channel"), r.channel);
        row.insert(QStringLiteral("width"), r.width);
        row.insert(QStringLiteral("center"), r.center);
        row.insert(QStringLiteral("dbm"), r.dbm);
        row.insert(QStringLiteral("load"), r.load);
        row.insert(QStringLiteral("stations"), r.stations);
        row.insert(QStringLiteral("quality"), r.quality);
        row.insert(QStringLiteral("linked"), r.linked);
        row.insert(QStringLiteral("maxRate"), r.maxRate);
        row.insert(QStringLiteral("stamp"), QJsonValue(static_cast<qint64>(r.stamp)));
        rows.append(row);

        QJsonObject telemetryEntry;
        telemetryEntry.insert(QStringLiteral("country"), QJsonValue(r.country.isEmpty() ? QStringLiteral("") : r.country));
        telemetryEntry.insert(QStringLiteral("pmf"), QJsonValue(r.pmf.isEmpty() ? QStringLiteral("") : r.pmf));
        telemetryEntry.insert(QStringLiteral("basicRates"), QJsonValue(r.basicRates.isEmpty() ? QStringLiteral("") : r.basicRates));
        telemetryEntry.insert(QStringLiteral("beaconTU"), QJsonValue::fromVariant(r.beaconTU));
        telemetry.insert(r.bssid, telemetryEntry);
    }

    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("acs-wifi-1"));
    root.insert(QStringLiteral("adapter"), data.adapter);
    root.insert(QStringLiteral("cached"), data.cached);
    root.insert(QStringLiteral("savedUtc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    root.insert(QStringLiteral("rows"), rows);
    root.insert(QStringLiteral("telemetry"), telemetry);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (payload.size() > maxBytes) {
        return QStringLiteral("Cannot save survey: the survey data exceeds the 8 MiB limit.");
    }

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        const QString detail = file.errorString();
        return detail.isEmpty()
            ? QStringLiteral("Cannot open the survey file for writing.")
            : QStringLiteral("Cannot open the survey file for writing: %1").arg(detail);
    }

    const qint64 written = file.write(payload);
    if (written != payload.size()) {
        const QString detail = file.errorString();
        file.cancelWriting();
        return detail.isEmpty()
            ? QStringLiteral("Cannot write the survey file.")
            : QStringLiteral("Cannot write the survey file: %1").arg(detail);
    }

    if (!file.commit()) {
        const QString detail = file.errorString();
        return detail.isEmpty()
            ? QStringLiteral("Cannot finalize the survey file.")
            : QStringLiteral("Cannot finalize the survey file: %1").arg(detail);
    }

    return QString();
}

}
