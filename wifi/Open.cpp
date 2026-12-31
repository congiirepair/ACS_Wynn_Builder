#include "Model.h"
namespace Wifi {
Reading openSurvey(QString path) {
    const QString error = QStringLiteral("Invalid survey file");
    auto fail = [&]() { Reading r; r.error = error; return r; };
    QFile file(path); const qint64 limit = 8 * 1024 * 1024;
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return fail();
    const QByteArray data = file.read(limit + 1);
    if (data.size() > limit) return fail();
    QJsonParseError pe; const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) return fail();
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != QStringLiteral("acs-wifi-1")) return fail();
    const QJsonValue av = root.value(QStringLiteral("adapter")), cv = root.value(QStringLiteral("cached")), rv = root.value(QStringLiteral("rows"));
    if (!av.isString() || av.toString().size() > 256 || !cv.isBool() || !rv.isArray()) return fail();
    const QJsonArray rows = rv.toArray();
    if (rows.isEmpty() || rows.size() > 4096) return fail();
    const QJsonValue telemetryValue = root.value(QStringLiteral("telemetry"));
    if (!telemetryValue.isUndefined() && !telemetryValue.isObject()) return fail();
    const QJsonObject telemetry = telemetryValue.toObject();
    const QSet<QString> required = { QStringLiteral("ssid"), QStringLiteral("bssid"), QStringLiteral("band"), QStringLiteral("security"), QStringLiteral("phy"), QStringLiteral("mhz"), QStringLiteral("channel"), QStringLiteral("width"), QStringLiteral("center"), QStringLiteral("dbm"), QStringLiteral("load"), QStringLiteral("stations"), QStringLiteral("quality"), QStringLiteral("linked"), QStringLiteral("maxRate"), QStringLiteral("stamp") };
    auto text = [](const QJsonValue &v, qsizetype max, bool *ok) { if (!v.isString()) { *ok = false; return QString(); } const QString s = v.toString(); if (s.size() > max) *ok = false; return s; };
    auto integer = [](const QJsonValue &v, double lo, double hi, qint64 *out) { if (!v.isDouble()) return false; const double d = v.toDouble(); if (!(d >= lo && d <= hi)) return false; const qint64 n = static_cast<qint64>(d); if (static_cast<double>(n) != d) return false; *out = n; return true; };
    const QRegularExpression bssidRe(QStringLiteral("^[0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){5}$"));
    QList<Radio> list;
    for (const QJsonValue &value : rows) {
        if (!value.isObject()) return fail();
        const QJsonObject o = value.toObject(); const QStringList keys = o.keys();
        if (keys.size() != required.size()) return fail();
        for (const QString &key : keys) if (!required.contains(key)) return fail();
        bool ok = true;
        const QString ssid = text(o.value(QStringLiteral("ssid")), 32, &ok), bssid = text(o.value(QStringLiteral("bssid")), 17, &ok), security = text(o.value(QStringLiteral("security")), 64, &ok), phy = text(o.value(QStringLiteral("phy")), 32, &ok);
        if (!ok || !bssidRe.match(bssid).hasMatch()) return fail();
        qint64 mhz = 0, width = 0, center = 0, dbm = 0, load = 0, stations = 0, quality = 0, stamp = 0;
        if (!integer(o.value(QStringLiteral("mhz")), 0, 100000, &mhz) || !integer(o.value(QStringLiteral("width")), 0, 320, &width) || !(width == 0 || width == 20 || width == 40 || width == 80 || width == 160 || width == 320)) return fail();
        if (!integer(o.value(QStringLiteral("center")), 0, 100000, &center) || !integer(o.value(QStringLiteral("dbm")), -128, -1, &dbm) || !integer(o.value(QStringLiteral("load")), -1, 100, &load) || !integer(o.value(QStringLiteral("stations")), -1, 65535, &stations) || !integer(o.value(QStringLiteral("quality")), -1, 100, &quality) || !integer(o.value(QStringLiteral("stamp")), 0, 4102444800000.0, &stamp)) return fail();
        const QJsonValue lv = o.value(QStringLiteral("linked")), mr = o.value(QStringLiteral("maxRate"));
        const double rate = mr.toDouble();
        if (!lv.isBool() || !mr.isDouble() || !(rate >= 0 && rate - rate == 0)) return fail();
        Radio r; r.ssid = ssid; r.bssid = bssid; r.security = security; r.phy = phy;
        r.mhz = static_cast<int>(mhz); r.width = static_cast<int>(width); r.center = static_cast<int>(center); r.dbm = static_cast<int>(dbm);
        r.load = static_cast<int>(load); r.stations = static_cast<int>(stations); r.quality = static_cast<int>(quality); r.stamp = stamp;
        r.linked = lv.toBool(); r.maxRate = rate; r.band = bandFor(r.mhz); r.channel = channelFor(r.mhz);
        const QJsonValue entryValue = telemetry.value(bssid);
        if (!entryValue.isUndefined()) {
            if (!entryValue.isObject()) return fail();
            const QJsonObject t = entryValue.toObject();
            r.country = text(t.value(QStringLiteral("country")), 2, &ok);
            r.pmf = text(t.value(QStringLiteral("pmf")), 32, &ok);
            r.basicRates = text(t.value(QStringLiteral("basicRates")), 512, &ok);
            qint64 beaconTU = 0;
            if (!ok || !integer(t.value(QStringLiteral("beaconTU")), 0, 65535, &beaconTU)) return fail();
            r.beaconTU = static_cast<int>(beaconTU);
        }
        list.append(r);
    }
    Reading r; r.rows = list; r.adapter = av.toString(); r.cached = cv.toBool(); return r;
}
}
